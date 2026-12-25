# Platform Porting Guide (`typewriterd`)

`typewriterd` separates OS-independent audio DSP, key routing, configuration, and IPC libraries from macOS-specific platform adapters so the engine can be ported cleanly to Linux (`evdev` + PipeWire) and Windows (`RawInput` + WASAPI).

## 1. Reusable OS-Independent Libraries

All non-platform modules in `CMakeLists.txt` use portable C++20 without AppKit, Cocoa, or CoreAudio dependencies:

| Target / Module | Key Headers & Sources | Responsibilities |
| --- | --- | --- |
| `typewriter_core` | `include/typewriter/core/*.hpp`, `src/core/*.cpp` | `Config` JSON persistence and validation (`config.cpp`), `KeyRouter` deduplication/cadence dynamics/pan/margin bell (`key_router.cpp`), `SpscRingBuffer` wait-free 512-slot bridge (`spsc_ring_buffer.hpp`), `HotkeySpec` parser/formatter (`hotkey.cpp`), and lock-free `SessionStats` (`session_stats.cpp`) |
| `typewriter_audio` | `include/typewriter/audio/*.hpp`, `src/audio/*.cpp` | 64-voice `PolyphonicMixer` with linear resampling, de-click stealing, stereo desk reflections, soft limiter, and ~140 Hz 1-pole high-pass filter (`polyphonic_mixer.cpp`); `SoundBank` atomic epoch swap (`sound_bank.cpp`); 5 physical DSP synths (`typewriter_synth.cpp`); RIFF WAV decoder (`wav_loader.cpp`); Mechvibes/Bucklespring converter (`pack_importer.cpp`) |
| `typewriter_ipc` | `include/typewriter/ipc/control_protocol.hpp`, `src/ipc/control_protocol.cpp` | Request/response framing over local stream sockets (`typewriterctl` <-> `typewriterd`) |

When building on non-macOS targets, `CMakeLists.txt` should conditionally compile `typewriter_platform_<os>` instead of `typewriter_platform_macos`, keeping `typewriter_core`, `typewriter_audio`, and `typewriter_ipc` unchanged.

## 2. Platform Interface Contracts (`include/typewriter/platform/`)

New platform ports must implement the abstract interfaces under `include/typewriter/platform/` (alongside a platform file-watcher / context adapter mirroring `src/platform/macos/`):

1. **`IInputBackend` (`include/typewriter/platform/i_input_backend.hpp`)**
   - Emits normalized `KeyEvent` structs (hardware physical key ID, key `KeyCategory`, `KeyAction::Down` / `Up` / `Repeat`, timestamp in nanoseconds, and source flag).
   - Evaluates configured `HotkeySpec` shortcuts (`toggle_hotkey`, `next_pack_hotkey`) locally without swallowing normal user keystrokes.
   - Supports non-fatal startup when permissions are temporarily missing and invokes a permissions-changed callback once grants appear without restarting the daemon.
   - Must treat internal and external physical keyboards identically: **external keyboards are never auto-muted**.

2. **`IAudioBackend` (`include/typewriter/platform/i_audio_backend.hpp`)**
   - Opens the default output stream at the configured sample rate and buffer frame hint, invoking the shared `PolyphonicMixer::render(...)` callback in non-interleaved float32 stereo.
   - Populates `AudioDeviceInfo` (`name`, persistent `uid`, `sample_rate`, `buffer_frames`, `is_builtin_speaker`) so `config.json` `device_profiles` can restore per-device volume, low-cut HPF, and active sound pack across output hot-swaps.
   - Signals idle suspend/wake transitions back to the lifecycle thread when the mixer reports continuous silent frames past `idle_timeout_ms`.

3. **`IPowerMonitor` (`include/typewriter/platform/i_power_monitor.hpp`)**
   - `start(Callback on_will_sleep, Callback on_did_wake)` notifies the daemon before suspend (flush voices, pause output) and after resume (reset hardware streams and modifier state).
   - `stop()` unregisters OS sleep/wake listeners on shutdown.

4. **Context, Config Watcher, and Tray UI (`src/platform/<os>/`)**
   - Frontmost application identifier + active-microphone detection for Smart Auto-Mute (`mute_on_mic_active`, `app_rules`).
   - Directory-level config file watcher with ~250 ms debounce for external `config.json` hot-reload.
   - Optional desktop system tray and CLI IPC transport (Unix domain socket on Linux; Named Pipe or `AF_UNIX` on Windows 10+).

## 3. Recommended Linux Port Strategy (`evdev` + PipeWire)

- **Input (`LinuxInputBackend`)**:
  - Open `/dev/input/event*` keyboard devices read-only via `libevdev` / `epoll` (requires membership in the `input` group or a `udev` rule, or optionally X11 XI2 / Wayland portal fallback). Never use `EVIOCGRAB` so other apps continue receiving unmodified events.
  - Map Linux `KEY_*` scancodes onto `typewriter::KeyCategory` and aligned `physical_id` values (`0x0000..` space).
- **Audio (`PipeWireAudioBackend`)**:
  - Stream float32 stereo frames via `pw_stream` (`PW_MEDIA_CATEGORY_PLAYBACK`, `PW_KEY_NODE_LATENCY` driven by `preferred_buffer_frames`).
  - Derive stable device `uid` from PipeWire node `node.name` / ALSA card ID and detect internal laptop speakers from ALSA jack/port metadata.
- **Context & Watcher**:
  - Watch config directory via `inotify` (`IN_CLOSE_WRITE | IN_MOVED_TO`).
  - Monitor active capture streams via PipeWire registry (`Media/Category = Capture`) and frontmost window app ID via X11 `_NET_ACTIVE_WINDOW` / `WM_CLASS` or compositor protocol.

## 4. Recommended Windows Port Strategy (`RawInput` + WASAPI)

- **Input (`WindowsInputBackend`)**:
  - Register a hidden message-only window (`HWND_MESSAGE`) with `RegisterRawInputDevices` (`RIDEV_INPUTSINK`) for `RIM_TYPEKEYBOARD`.
  - Distinguish extended keys (`RI_KEY_E0` / `RI_KEY_E1`) when computing `physical_id` and track left/right modifier state consistently.
- **Audio (`WasapiAudioBackend`)**:
  - Use shared-mode event-driven `IAudioClient3::InitializeSharedAudioStream` (Win10+) for low-latency buffer frames, falling back to `IAudioClient` where needed.
  - Use `IMMDevice::GetId()` for stable `AudioDeviceInfo::uid` and `PKEY_AudioEndpoint_FormFactor` (`Speakers` vs `Headphones`) plus `IMMNotificationClient` for hot-swap updates.
  - Query `IAudioSessionManager2` capture sessions (`AudioSessionStateActive`) on capture endpoints for `mute_on_mic_active`.
- **Context & Watcher**:
  - `SetWinEventHook(EVENT_SYSTEM_FOREGROUND, ...)` mapped to executable basename / AppUserModelID for `app_rules`.
  - `ReadDirectoryChangesW` on `%APPDATA%\typewriterd` for hot-reload, plus `WM_POWERBROADCAST` (`PBT_APMSUSPEND` / `PBT_APMRESUMEAUTOMATIC`) for `IPowerMonitor`.
