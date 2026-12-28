# Changelog

All notable changes to `typewriterd` are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed

- Revised cross-platform documentation (`README.md`, `docs/installation.md`, `docs/architecture.md`, `docs/sound-packs.md`, `docs/porting-guide.md`) and added `CHANGELOG.md` for macOS and Windows parity.

## [0.5.0] - 2026-12-28

### Added

- Full **Windows 10/11 (x64)** platform support with feature and UX parity to macOS:
  - Portable `DaemonRuntime` orchestrator (`include/typewriter/daemon/daemon_runtime.hpp`, `src/daemon/daemon_runtime.cpp`), UTF-8 path helpers (`path_utils`), shared EN/KO localization table (`l10n_table`), and formal platform interfaces (`i_input_backend.hpp`, `i_context_monitor.hpp`, `i_config_watcher.hpp`, `i_audio_decoder.hpp`, `ui_types.hpp`).
  - Owner-DACL Windows Named Pipe IPC (`PIPE_REJECT_REMOTE_CLIENTS`, overlapped I/O) and per-user Named Mutex (`Local\TypewriterDaemon_*`) alongside existing macOS `AF_UNIX` + `flock`.
  - `WindowsInputBackend`: passive `RawInput` (`RIDEV_INPUTSINK` on `HWND_MESSAGE`), `E0`/`E1` scancode normalization, PS/2 `0xFF` fake-Shift discard, held-key Down/Repeat/Up tracking, Korean `VK_HANGUL`/`VK_HANJA` mapping, `RegisterHotKey` global shortcuts, and Secure Desktop / `WTS_SESSION_LOCK` detection.
  - `WindowsAudioBackend`: event-driven WASAPI Shared Mode (`IAudioClient3` low-latency with `IAudioClient` fallback), MMCSS `"Pro Audio"` thread priority, `IMMNotificationClient` hot-swaps, `IKsJackDescription` internal speaker detection, exclusive-mode (`AUDCLNT_E_DEVICE_IN_USE`) retry backoff, and auto-idle stream stop.
  - `WindowsContextMonitor`: `SetWinEventHook` foreground tracking with UWP `ApplicationFrameHost.exe` unwrapping, UIPI elevated-window detection (`AutoMuteReason::ElevatedWindow`), `IAudioSessionManager2` active microphone monitoring, and peak-verified `IAudioMeterInformation` media-boost detection with 1200 ms hysteresis.
  - `WindowsAudioDecoder` (Media Foundation `IMFSourceReader` with `ffmpeg.exe` fallback), `WindowsConfigWatcher` (overlapped `ReadDirectoryChangesW`), `WindowsPowerMonitor` (`PowerRegisterSuspendResumeNotification`), HKCU Run login item, and WinHTTP on-demand GitHub release update checker.
  - Native Win32 UI: `WindowsTrayController` (`Shell_NotifyIconW` light/dark-aware icon, localized EN/KO context menu, and left-click Volume Slider Flyout) and DPI-aware 3-tab Common Controls v6 `WindowsPreferencesWindow` (Running Apps picker, ListView App Rules editor, interactive Hotkey Recorder, and `IFileOpenDialog` pack importer).
- Windows packaging and automation:
  - Self-contained SHA-256-verified GUI/Silent installer (`TypewriterDaemon-0.5.0-windows-x64-setup.exe` with `uninstall.exe`), portable `.zip`, WinGet singleton manifest (`packaging/winget/kcenon.TypewriterDaemon.yaml`), and PowerShell scripts (`scripts/{package-windows,install-agent,uninstall-agent,install-buckling-pack,generate-winget-manifest,build-ico}.ps1`).
  - Windows unit/platform test suites (`tests/test_win_keycode_map.cpp`, `tests/test_win_platform.cpp`), UTF-8 path config tests, and multi-OS GitHub Actions CI & release jobs (`windows-latest` alongside `macos-15` and `ubuntu-latest`).

### Changed

- `CMakePresets.json` omits a hardcoded Visual Studio generator version on `windows-*` presets so Visual Studio 2022 and Visual Studio 2026 are auto-detected cleanly.
- Default Windows `toggle_hotkey` is `"ctrl+opt+shift+m"` (`Ctrl+Alt+Shift+M`) to avoid the Windows 11 `Ctrl+Alt+Win` Microsoft 365 shortcut reservation, and `evaluate_app_rule` supports case-insensitive fallback for Windows executable names.

## [0.4.0] - 2026-12-26

### Added

- 10 additional zero-dependency MIT clean-room modal DSP sound packs (`selectric`, `topre-pbt`, `holy-panda`, `eg-oreo`, `eg-crystal-purple`, `cherry-brown`, `mx-red`, `mx-black-pbt`, `alps-white`, `silent-tactile`), bringing the total to 15 built-in DSP presets plus recorded `buckling`.
- Global `pitch_semitones` (`-6..+6` st) and 1.4 kHz `tone_tilt` (`-1..+1`) acoustic shaping controls, plus `*` `favorite_packs` pinning and hotkey cycling.
- Media-aware auto-boost (`media_boost_enabled`, `media_boost_db`, and ~2.8 kHz click presence lift) driven by CoreAudio Process Object listeners, alongside CoreAudio HAL buffer-size and Hog Mode coexistence.
- Mechvibes v2 sprite importer (`config_version: "2"`), optional `ffmpeg` `.ogg` fallback, 1-click **Mute Active App** / **Use Current Pack for Active App** actions, and 6-stroke **Typing Rhythm Preview** (`typewriterctl test preview`).

## [0.3.0] - 2026-12-25

### Added

- Zero-restart macOS Input Monitoring auto-recovery (2-second TCC polling) and `scripts/setup-local-signing.sh` for persistent local code signing.
- Configurable global hotkeys (`HotkeySpec` for `toggle_hotkey` and `next_pack_hotkey`) with interactive GUI Hotkey Recorder.
- RT-safe ~140 Hz `low_cut_enabled` high-pass filter, persistent output device UID profiles (`remember_device_profiles`, `device_profiles`), and memory-only `SessionStats` (`typewriterctl stats`).
- Structured 3-tab native AppKit Preferences window (`MacOSPreferencesWindow`) with graphical App Rules editor.
- Automated tag release workflow (`.github/workflows/release.yml`), public Homebrew Tap integration (`kcenon/homebrew-tap`), and `docs/porting-guide.md`.

## [0.2.0] - 2026-12-25

### Added

- Smart Auto-Mute context awareness: `mute_on_builtin_speaker`, `mute_on_mic_active`, privacy-preserving `app_rules`, and global mute toggle shortcut.
- Acoustic realism upgrades: typing cadence `velocity_dynamics`, RT-safe stereo early reflections (`room_resonance`), three new DSP switch presets (`topre`, `linear`, `mx-blue`), pack loudness normalization (`normalize_packs`), and Mechvibes v1 / Bucklespring `typewriterctl import-pack`.
- Live `config.json` hot-reload (`MacOSConfigWatcher`), inline menu bar volume slider, AppKit Preferences window, English/Korean localization, explicit-click update check, Homebrew Cask manifest, and fast path-filtered CI.

## [0.1.0] - 2026-12-25

### Added

- Initial C++20 macOS typewriter sound daemon using passive `CGEventTap` + `IOHIDManager`, lock-free `SpscRingBuffer`, 64-voice `PolyphonicMixer`, and CoreAudio `DefaultOutput` with auto-idle hardware suspension.
- IBM Model M `buckling` WAV pack loader (`scripts/install-buckling-pack.sh`) with built-in `buckling-dsp` and `typewriter` synthesizers.
- POSIX `AF_UNIX` JSON control protocol, `typewriterctl` CLI, `SMAppService` Launch at Login, `launchd` user agent scripts, Universal `arm64`/`x86_64` `.dmg`/`.pkg`/`.zip` packaging, MIT license, and GitHub Actions CI.

[Unreleased]: https://github.com/kcenon/typewriterd/compare/v0.4.0...HEAD
[0.5.0]: https://github.com/kcenon/typewriterd/compare/v0.4.0...HEAD
[0.4.0]: https://github.com/kcenon/typewriterd/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/kcenon/typewriterd/compare/v0.1.0...v0.3.0
[0.2.0]: https://github.com/kcenon/typewriterd/compare/v0.1.0...65320f9
[0.1.0]: https://github.com/kcenon/typewriterd/releases/tag/v0.1.0
