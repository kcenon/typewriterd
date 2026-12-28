# Platform Porting Guide (`typewriterd`)

`typewriterd` separates OS-independent audio DSP, key routing, configuration, IPC, and daemon orchestration from platform-specific adapters. First-class backends currently ship for **macOS** (`CGEventTap` + `IOHIDManager` + CoreAudio + AppKit) and **Windows 10/11 x64** (`RawInput` + WASAPI + Win32 Common Controls v6), providing a clean blueprint for future ports such as **Linux (`evdev` + PipeWire)**.

## 1. Reusable OS-Independent Libraries

All non-platform modules in `CMakeLists.txt` use portable C++20 without AppKit, CoreAudio, or Win32 dependencies:

| Target / Module | Key Headers & Sources | Responsibilities |
| --- | --- | --- |
| `typewriter_core` | `include/typewriter/core/*.hpp`, `src/core/*.cpp` | `Config` JSON persistence and validation (`config.cpp`), UTF-8 path helpers (`path_utils.cpp`), shared EN/KO `\uXXXX` localization table (`l10n_table.cpp`), `KeyRouter` deduplication/cadence dynamics/pan/margin bell (`key_router.cpp`), `SpscRingBuffer` wait-free 512-slot bridge (`spsc_ring_buffer.hpp`), `HotkeySpec` parser/formatter (`hotkey.cpp`), and lock-free `SessionStats` (`session_stats.cpp`) |
| `typewriter_audio` | `include/typewriter/audio/*.hpp`, `src/audio/*.cpp` | 64-voice `PolyphonicMixer` with linear resampling, `pitch_semitones`, 1.4 kHz `tone_tilt`, de-click stealing, 4096-frame stereo desk reflections, ~140 Hz low-cut HPF, ~2.8 kHz `media_boost`, and soft limiter (`polyphonic_mixer.cpp`); `SoundBank` atomic epoch swap (`sound_bank.cpp`); **15** built-in MIT physical DSP synths (`typewriter_synth.cpp`); RIFF WAV decoder (`wav_loader.cpp`); Mechvibes v1/v2 & Bucklespring converter (`pack_importer.cpp`) |
| `typewriter_ipc` | `include/typewriter/ipc/control_protocol.hpp`, `src/ipc/control_protocol.cpp` | Line-delimited JSON request/response transport over POSIX `AF_UNIX` domain sockets (macOS/Linux) and owner-SID DACL Named Pipes (Windows) |
| `DaemonRuntime` | `include/typewriter/daemon/daemon_runtime.hpp`, `src/daemon/daemon_runtime.cpp` | Portable daemon coordinator wiring platform backends, Smart Auto-Mute arbitration, per-device profile persistence, pack loading, `SessionStats`, self-test runner, UI snapshots/actions, and IPC command handlers |

When adding a new OS target, `CMakeLists.txt` compiles `typewriter_platform_<os>` plus a thin `src/daemon/main_<os>.cpp` entrypoint that instantiates platform adapters and runs `DaemonRuntime`, leaving `typewriter_core`, `typewriter_audio`, `typewriter_ipc`, and `daemon_runtime.cpp` unchanged.

## 2. Platform Interface Contracts (`include/typewriter/platform/`)

New platform ports implement the abstract interfaces under `include/typewriter/platform/`:

1. **`IInputBackend` (`include/typewriter/platform/i_input_backend.hpp`)**
   - Emits normalized `KeyEvent` structs (hardware physical key ID, `KeyCategory`, `KeyAction::Down` / `Up` / `Repeat`, monotonic timestamp in nanoseconds, and `InputSource`).
   - Evaluates configured `HotkeySpec` shortcuts (`toggle_hotkey`, `next_pack_hotkey`) without swallowing normal user keystrokes.
   - Supports non-fatal startup when permissions are temporarily missing and invokes a permissions-changed callback once grants appear without restarting the daemon.
   - Treats internal and external physical keyboards identically: **external keyboards are never auto-muted**.

2. **`IAudioBackend` (`include/typewriter/platform/i_audio_backend.hpp`)**
   - Opens the default output stream at the configured sample rate and buffer frame hint, invoking the shared `PolyphonicMixer::render(...)` callback in non-interleaved float32 stereo.
   - Populates `AudioDeviceInfo` (`name`, persistent `uid`, `sample_rate`, `buffer_frames`, `is_builtin_speaker`) so `config.json` `device_profiles` can save and restore per-device audio settings across output hot-swaps.
   - Signals idle suspend/wake transitions back to the lifecycle thread when the mixer reports continuous silent frames past `idle_timeout_ms`.

3. **`IContextMonitor` (`include/typewriter/platform/i_context_monitor.hpp`)**
   - Tracks the active foreground application ID (bundle ID, `.exe` filename / UWP AUMID, or desktop app ID), active microphone capture state (`mute_on_mic_active`), active third-party media playback (`media_boost_enabled`), and optional privilege-boundary mute state (`is_elevated_window_blocked()`).

4. **`IConfigWatcher` (`include/typewriter/platform/i_config_watcher.hpp`)**
   - Watches the `config.json` parent directory with ~250 ms debounce and `suppress_next_change()` loopback prevention for live hot-reload.

5. **`IPowerMonitor` (`include/typewriter/platform/i_power_monitor.hpp`)**
   - `start(Callback on_will_sleep, Callback on_did_wake)` notifies the daemon before suspend (flush voices, stop stream) and after resume (reopen hardware streams and reset modifier state).

6. **`IAudioDecoder` (`include/typewriter/platform/i_audio_decoder.hpp`)**
   - Provides a `FallbackDecoderFn` decoding non-WAV formats (e.g., `.mp3`, `.m4a`, `.caf`, `.flac`, `.ogg`) to mono float32 resampled at the target sample rate.

7. **Desktop UI & Login Item (`include/typewriter/platform/ui_types.hpp`)**
   - `ITrayController` and `IPreferencesWindow` consume `StatusBarSnapshot` / `PreferencesSnapshot` and dispatch user edits back to `DaemonRuntime` via `StatusBarActions` / `PreferencesCallbacks`.

## 3. Recommended Linux Port Strategy (`evdev` + PipeWire)

- **Input (`LinuxInputBackend`)**:
  - Open `/dev/input/event*` keyboard devices read-only via `libevdev` / `epoll` (requires membership in the `input` group or a `udev` rule, or optionally X11 XI2 / Wayland portal fallback). Never use `EVIOCGRAB` so other apps continue receiving unmodified events.
  - Map Linux `KEY_*` scancodes onto `typewriter::KeyCategory` and aligned `physical_id` values (`0x0000..` space).
- **Audio (`PipeWireAudioBackend`)**:
  - Stream float32 stereo frames via `pw_stream` (`PW_MEDIA_CATEGORY_PLAYBACK`, `PW_KEY_NODE_LATENCY` driven by `preferred_buffer_frames`).
  - Derive stable device `uid` from PipeWire node `node.name` / ALSA card ID and detect internal laptop speakers from ALSA jack/port metadata.
- **Context, Watcher & UI**:
  - Watch config directory via `inotify` (`IN_CLOSE_WRITE | IN_MOVED_TO`).
  - Monitor active capture and playback streams via PipeWire registry (`Media/Category = Capture` / `Playback`) and frontmost window app ID via X11 `_NET_ACTIVE_WINDOW` / `WM_CLASS` or compositor protocol.
  - Provide an optional StatusNotifierItem (`D-Bus`) tray controller reusing `ui_types.hpp` and `l10n_table.cpp`.

## 4. Windows Port Architecture (`RawInput` + WASAPI) -- Implemented

The Windows 10/11 (`x64`) backend under `src/platform/windows/` and `src/daemon/main_win.cpp` implements all platform contracts with full parity to macOS:

- **Input (`WindowsInputBackend` + `win_keycode_map.cpp`)**:
  - Passive `RawInput` (`RIDEV_INPUTSINK`) on a hidden `HWND_MESSAGE` window for `RIM_TYPEKEYBOARD` with a 512-slot held-key table separating `KeyAction::Down` vs `KeyAction::Repeat`, `RI_KEY_E0`/`RI_KEY_E1` scancode normalization, PS/2 `0xFF` fake-Shift filtering, Korean `VK_HANGUL`/`VK_HANJA` mapping, and `RegisterHotKey` (`MOD_NOREPEAT`) global hotkeys.
  - Detects Secure Desktop (`OpenInputDesktop` / `WTS_SESSION_LOCK`) and resets held-key state cleanly.
- **Audio (`WindowsAudioBackend`)**:
  - Event-driven WASAPI Shared Mode (`IAudioClient3::InitializeSharedAudioStream` with `IAudioClient::Initialize` fallback) on an MMCSS `"Pro Audio"` thread, `IMMDevice::GetId()` UID profiles, `PKEY_AudioEndpoint_FormFactor` + `IKsJackDescription` internal speaker detection, `IMMNotificationClient` hot-swaps, exclusive-mode (`AUDCLNT_E_DEVICE_IN_USE`) exponential backoff recovery, and `AUDCLNT_BUFFERFLAGS_SILENT` + auto-idle suspension.
- **Context, Watcher, Power, Decoder & IPC**:
  - `WindowsContextMonitor`: `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)` with UWP `ApplicationFrameHost.exe` unwrapping, UIPI Integrity Level detection (`AutoMuteReason::ElevatedWindow`), `IAudioSessionManager2` capture mic monitoring, and `IAudioMeterInformation` peak-verified media playback detection (1200 ms release hysteresis).
  - `WindowsConfigWatcher`: Overlapped `ReadDirectoryChangesW` on `%APPDATA%\typewriterd` with 250 ms debounce and self-write suppression.
  - `WindowsPowerMonitor`: `PowerRegisterSuspendResumeNotification` covering S3 and Modern Standby (S0ix).
  - `win_audio_decoder.cpp`: Media Foundation `IMFSourceReader` with `CreateProcessW` `ffmpeg.exe` fallback.
  - IPC & Singleton: Per-user owner-DACL Named Pipes (`PIPE_REJECT_REMOTE_CLIENTS`) and `Local\TypewriterDaemon_*` Named Mutex.
- **Native UI & Packaging**:
  - `WindowsTrayController` (`Shell_NotifyIconW` light/dark-aware icon, localized EN/KO menu, and left-click Volume Slider Flyout), `WindowsPreferencesWindow` (DPI-aware 3-tab Common Controls v6 dialog with Running Apps picker, ListView App Rules editor, thread-local `WH_KEYBOARD` Hotkey Recorder, and `IFileOpenDialog` pack importer), `win_login_item` (`HKCU\...\Run`), `win_updater` (WinHTTP), and self-contained `TypewriterDaemon-<version>-windows-x64-setup.exe` + WinGet manifest.
