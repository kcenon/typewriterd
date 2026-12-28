# Architecture & Threading Model

`typewriterd` is engineered around strict real-time audio safety and cross-platform modularity: a portable `DaemonRuntime` (`src/daemon/daemon_runtime.cpp`) coordinates native macOS and Windows adapters around a shared lock-free keystroke-to-audio pipeline with zero heap allocations and zero locks on the audio render thread.

![Cross-Platform Real-Time Audio Pipeline and Threading Architecture](images/architecture.svg)

## Cross-Platform System Overview

```mermaid
flowchart LR
    subgraph Input["Thread 1: Passive Input"]
        MacIn["macOS: CGEventTap + IOHIDManager"]
        WinIn["Windows: RawInput RIDEV_INPUTSINK + RegisterHotKey"]
    end

    Router["KeyRouter (15 ms dedup, cadence velocity, pan, bell)"]
    Ring["SpscRingBuffer (512 slots, wait-free)"]

    subgraph Audio["Thread 2: Real-Time Audio Render"]
        Mixer["PolyphonicMixer (64 voices, pitch, tone, room, HPF, boost, tanh)"]
        MacOut["macOS: CoreAudio DefaultOutput AU"]
        WinOut["Windows: WASAPI IAudioClient3 + MMCSS Pro Audio"]
    end

    subgraph Runtime["DaemonRuntime (Shared Portable Core)"]
        Ctx["IContextMonitor (Active App, Mic, Media, UIPI)"]
        Watch["IConfigWatcher (Hot-Reload) + IPowerMonitor"]
        IPC["ControlServer (AF_UNIX / Owner-DACL Named Pipe)"]
        UI["ITrayController + IPreferencesWindow (AppKit / Win32)"]
    end

    MacIn --> Router
    WinIn --> Router
    Router --> Ring
    Ring --> Mixer
    Mixer --> MacOut
    Mixer --> WinOut
    Runtime -.-> Router
    Runtime -.-> Mixer
```

## 1. Passive Input Pipeline (`Thread 1`)

### macOS (`MacOSInputBackend`)

A single high-priority `CFRunLoop` (`QOS_CLASS_USER_INTERACTIVE`) listens passively to two complementary macOS input subsystems:

| Key / Signal Group | Primary Source | Notes |
| --- | --- | --- |
| Typing keys, Space, Return, Backspace, Tab, Escape, Arrows | `CGEventTap` (`.listenOnly`) | Passive listener; never injects delays or drops OS keystrokes |
| Global toggle & next-pack hotkeys | `CGEventTap` | Lock-free atomic specs (`toggle_hotkey`, `next_pack_hotkey`); suppresses only matched hotkey press without muting normal typing |
| Input Monitoring permission recovery | `IInputBackend` 2 s timer | Allows startup even before TCC approval and attaches `CGEventTap` + `IOHIDManager` automatically when granted without daemon restart |
| Shift, Control, Option, Command (L/R) | `CGEventTap` (`kCGEventFlagsChanged`) | Tracks simultaneous modifier bitmasks accurately across multi-key holds |
| Caps Lock (including fast IME switching taps) | `CGEventTap` + `IOHIDManager` | `IOHIDManager` captures short Caps Lock taps omitted by some apps |
| Fn / Globe, Volume, Brightness, Playback (`NX_SYSDEFINED`) | `IOHIDManager` (`kIOHIDOptionsTypeNone`) + `CGEventTap` | Handles AppleVendorTopCase Fn (`0xFF/0x03`), Consumer Globe (`0x0C/0x029D`), and media keys |
| Secure Password Fields | 500 ms timer (`IsSecureEventInputEnabled()`) + hot-path check | Automatically mutes keystroke audio whenever Secure Event Input is active |

### Windows (`WindowsInputBackend`)

A dedicated Win32 message thread hosts a hidden `HWND_MESSAGE` window receiving passive keyboard scancodes via `RawInput` without installing any global `WH_KEYBOARD_LL` hook:

| Key / Signal Group | Primary Source | Notes |
| --- | --- | --- |
| All physical keys (`RIM_TYPEKEYBOARD`) | `RegisterRawInputDevices` (`RIDEV_INPUTSINK`) + `WM_INPUT` | Receives hardware make codes and `RI_KEY_E0`/`RI_KEY_E1` flags even in the background without seizing devices |
| Key-down vs. key-repeat differentiation | 512-slot held-key state table | `RawInput` emits repeated `WM_INPUT` keydowns while held; held state separates `KeyAction::Down` from `KeyAction::Repeat` and discards PS/2 `0xFF` fake-Shift prefixes |
| Extended, Korean IME & media keys | `win_keycode_map.cpp` | Distinguishes Left/Right modifiers, Numpad Enter (`E0 1C`), `F1-F24`, `VK_HANGUL`/`VK_HANJA` (`SystemAux`), `VK_VOLUME_*`, and `VK_MEDIA_*` |
| Global toggle & next-pack hotkeys | `RegisterHotKey` (`MOD_NOREPEAT`) | Posts `WM_HOTKEY` on the input thread; supports `ctrl`, `alt`/`opt`, `shift`, and `win`/`cmd` bindings |
| Secure Desktop & session lock | `OpenInputDesktop` + `WTSRegisterSessionNotification` | Clears held-key state and sets `secure_input` during UAC prompts and Lock Screen |

### Shared Deduplication, Cadence Velocity & Routing (`KeyRouter`)

1. Platform adapters map native keycodes/scancodes onto normalized `KeyCategory` values and aligned `physical_id` values (`macos_keycode_map.cpp` / `win_keycode_map.cpp`).
2. `KeyRouter` applies a **15 ms deduplication window** (`kDedupWindowNs`) per `(physical_id, action)` so dual-reported macOS events trigger once.
3. Inter-keystroke cadence dynamics (`velocity_dynamics`) measure `dt_ms` between keydowns to modulate gain and subtle pitch brightness naturally at faster typing speeds.
4. Repeated hold events obey `auto_repeat_enabled`, `auto_repeat_gain`, and `max_repeat_hz` rate limiting.
5. Variant selection avoids the "machine-gun effect" using round-robin sample rotation plus subtle pitch/gain jitter, while `stereo_pan_strength` pans keys across 7 physical keyboard columns.

## 2. Wait-Free Ring Bridge

`KeyRouter` emits a compact 16-byte trivially copyable `SoundTrigger` struct into `SpscRingBuffer<SoundTrigger, 512>`:

- Single-producer, single-consumer lock-free circular queue (`include/typewriter/core/spsc_ring_buffer.hpp`).
- Producer and consumer indices use `alignas(64)` cache-line isolation and `acquire`/`release` memory ordering.
- Excess bursts increment `triggers_dropped` atomically without blocking input handling or audio render callbacks.

## 3. Real-Time Audio Render Thread & `PolyphonicMixer` (`Thread 2`)

Both platforms invoke the identical RT-safe `PolyphonicMixer::render()` engine (`src/audio/polyphonic_mixer.cpp`) with zero allocations and zero locks:

- **64-voice polyphonic mixer (`PolyphonicMixer`)**: Linear fractional resampling adapts samples across output sample rates, per-voice jitter, cadence pitch variation, and global `pitch_semitones` (`-6..+6` st).
- **Spectral shaping (`tone_tilt` & `low_cut_enabled`)**: First-order 1.4 kHz tilt shelf (`tone_tilt` `-1.0..+1.0`) shapes warmth vs. crisp snap, and an optional ~140 Hz 1-pole high-pass filter (`low_cut_enabled`) removes desk rumble.
- **RT-safe stereo early reflection (`room_resonance`)**: A preallocated 4096-frame stereo delay ring (`std::array<float, 4096>`) synthesizes three prime-spaced early desk reflections (~3.1 ms, 6.7 ms, 11.3 ms scaled by sample rate) with one-pole damping and clean silent-tail detection.
- **Smoothed media-aware boost (`media_boost_enabled`)**: Applies `media_boost_db` (default `+12 dB`) and a ~2.8 kHz click presence lift while external media playback is active (strictly honoring `0%` silence).
- **De-clicked voice stealing & bounded soft limiting**: Saturated 64-voice slots hand off via short residual crossfade attenuation, and summed stereo output passes through `tanhf(scaled * 0.9f)` to prevent digital clipping.
- **Wait-free sound bank swapping**: Pack switches publish an immutable `SoundBank` via atomic pointer store and reclaim retired banks safely via `render_epoch_` coordination after the render thread advances.

### Platform Audio Backends

- **macOS (`MacOSAudioBackend`)**: Configures CoreAudio `kAudioUnitSubType_DefaultOutput` outputting non-interleaved Float32 stereo directly to the default HAL device. Preserves the active hardware buffer frame size when other apps are running (`kAudioDevicePropertyDeviceIsRunningSomewhere != 0`) or hold Hog Mode, listens to HAL stream/buffer/hog/service-restart notifications with exponential backoff retries, queries persistent `kAudioDevicePropertyDeviceUID` and `ispk`/`hdpn` data source for built-in speaker detection, and calls `AudioOutputUnitStop()` after `idle_timeout_ms`.
- **Windows (`WindowsAudioBackend`)**: Drives an event-driven WASAPI Shared Mode stream (`IAudioClient3::InitializeSharedAudioStream` low-latency fundamental period with automatic fallback to `IAudioClient::Initialize`) on a dedicated render thread boosted via MMCSS `AvSetMmThreadCharacteristicsW(L"Pro Audio")`. Writes `AUDCLNT_BUFFERFLAGS_SILENT` during silent frames before calling `IAudioClient::Stop()` after `idle_timeout_ms`, tracks default endpoint hot-swaps via `IMMNotificationClient`, resolves `IMMDevice::GetId()` for per-device profiles, inspects `PKEY_AudioEndpoint_FormFactor` + `IKsJackDescription` for internal laptop speakers, and retries `AUDCLNT_E_DEVICE_IN_USE` (exclusive-mode contention) with exponential backoff.

## 4. Shared `DaemonRuntime`, Context Monitors, Config Hot-Reload, IPC & Native UI

`DaemonRuntime` (`include/typewriter/daemon/daemon_runtime.hpp`, `src/daemon/daemon_runtime.cpp`) owns all cross-platform state transitions, Smart Auto-Mute arbitration, `SessionStats`, pack loading, per-device profile persistence, and IPC command dispatch. Platform entrypoints (`src/daemon/main.mm` on macOS, `src/daemon/main_win.cpp` on Windows) instantiate concrete adapters behind the interfaces in `include/typewriter/platform/`:

| Subsystem | macOS Implementation | Windows Implementation |
| --- | --- | --- |
| Active App, Mic & Media Context (`IContextMonitor`) | `MacOSContextMonitor`: `NSWorkspaceDidActivateApplicationNotification` (`bundleIdentifier` only), CoreAudio input streams, and CoreAudio Process Object output listeners (1200 ms hysteresis) | `WindowsContextMonitor`: `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)` with UWP `ApplicationFrameHost.exe` unwrapping, UIPI token integrity check (`AutoMuteReason::ElevatedWindow`), `IAudioSessionManager2` capture mic detection, and `IAudioMeterInformation` peak-verified media boost (1200 ms hysteresis) |
| Config Hot-Reload (`IConfigWatcher`) | `MacOSConfigWatcher`: `DISPATCH_SOURCE_TYPE_VNODE` on `~/.config/typewriterd` (250 ms debounce, self-save suppression) | `WindowsConfigWatcher`: overlapped `ReadDirectoryChangesW` on `%APPDATA%\typewriterd` (250 ms debounce, atomic `MoveFileExW` write + self-save suppression) |
| Sleep / Wake (`IPowerMonitor`) | `MacOSPowerMonitor`: `NSWorkspaceWillSleepNotification` / `DidWakeNotification` | `WindowsPowerMonitor`: `PowerRegisterSuspendResumeNotification` (S3 & Modern Standby S0ix) |
| Non-WAV Pack Decoder (`IAudioDecoder`) | `ExtAudioFile` (`.caf`, `.aiff`, `.m4a`, `.mp3`) + optional `ffmpeg` (`.ogg`) | Media Foundation `IMFSourceReader` (`.mp3`, `.m4a`, `.aac`, `.flac`, `.wma`) + optional `ffmpeg.exe` (`.ogg`) |
| Singleton Lock & IPC (`typewriter_ipc`) | `flock` lock file + POSIX `AF_UNIX` socket under `~/Library/Application Support/typewriterd/run/` | Per-user Named Mutex (`Local\TypewriterDaemon_*`) + owner-SID DACL Named Pipe (`PIPE_REJECT_REMOTE_CLIENTS`, overlapped I/O) hashed from `%LOCALAPPDATA%\typewriterd\run\control.sock` |
| Native UI (`ITrayController`, `IPreferencesWindow`) | `MacOSStatusBarController` (`NSStatusItem` + inline slider) & 3-tab `MacOSPreferencesWindow` (AppKit) + `SMAppService` login item | `WindowsTrayController` (`Shell_NotifyIconW` light/dark icon + left-click Volume Flyout + right-click menu) & DPI-aware 3-tab `WindowsPreferencesWindow` (Common Controls v6 + `IFileOpenDialog`) + `HKCU\...\Run` login item |
| Localization & Updates | Shared `l10n_table.cpp` (`EN`/`KO` `\uXXXX`) wrapped by `macos_l10n.mm` + `NSURLSession` on-demand release check | Shared `l10n_table.cpp` wrapped by `win_l10n.cpp` + WinHTTP async on-demand release check |

See [porting-guide.md](porting-guide.md) for the exact interface contracts and guidance for future Linux (`evdev` + PipeWire) support.

## 5. Privacy Guarantees

- Inspects hardware keycodes/scancodes, action states (`down` / `up` / `repeat`), and frontmost application identifiers (`bundleIdentifier` on macOS, executable filename / UWP AUMID on Windows) only.
- **macOS**: Never calls `UCKeyTranslate`, IME composition APIs, window-title readers, or accessibility text APIs; opens `CGEventTap` with `.listenOnly` and `IOHIDManager` with `kIOHIDOptionsTypeNone`.
- **Windows**: Never calls `ToUnicode`, `ToAscii`, `GetKeyboardState` text translation, or UI Automation text APIs; never installs a global `WH_KEYBOARD_LL` hook (`WH_KEYBOARD` is attached strictly thread-locally inside the Preferences Hotkey Recorder control while recording a shortcut).
- Never writes typed keystrokes, timings, or key categories to disk (`SessionStats` resides strictly in RAM).
