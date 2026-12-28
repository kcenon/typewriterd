# Architecture & Threading Model

`typewriterd` is engineered around strict real-time audio safety: keystroke detection runs in a hybrid input thread, events cross into a lock-free ring buffer, and CoreAudio renders polyphonic voices with zero heap allocations and zero locks on the audio callback thread.

![Real-Time Audio Pipeline and Threading Architecture](images/architecture.png)

## 1. Hybrid Input Pipeline (`Thread 1`)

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

### Deduplication, Cadence Velocity & Routing (`KeyRouter`)

Because both `CGEventTap` and `IOHIDManager` can observe the same physical keypress within a few milliseconds:

1. Platform adapters map both CG virtual keycodes and HID usage pages/usages onto aligned `physical_id` values (`src/platform/macos/macos_keycode_map.cpp`).
2. `KeyRouter` applies a **15 ms deduplication window** (`kDedupWindowNs`) per `(physical_id, action)` so dual-reported presses trigger once.
3. Inter-keystroke cadence dynamics (`velocity_dynamics`) measure `dt_ms` between keydowns to modulate gain and subtle pitch brightness naturally at faster typing cadences.
4. Repeated hold events follow `auto_repeat_enabled`, `auto_repeat_gain`, and `max_repeat_hz` rate limiting.
5. Variant selection avoids the "machine-gun effect" using round-robin sample rotation plus subtle pitch/gain jitter, while `stereo_pan_strength` pans keys across left/right output channels based on physical keyboard column.

## 2. Wait-Free Ring Bridge

`KeyRouter` emits a compact 16-byte trivially copyable `SoundTrigger` struct into `SpscRingBuffer<SoundTrigger, 512>`:

- Single-producer, single-consumer lock-free circular queue (`include/typewriter/core/spsc_ring_buffer.hpp`).
- Producer and consumer indices use `alignas(64)` cache-line isolation and `acquire`/`release` memory ordering.
- Excess bursts increment `triggers_dropped` atomically without blocking input handling or CoreAudio callbacks.

## 3. CoreAudio Real-Time Render Callback (`Thread 2`)

`MacOSAudioBackend` configures an AudioUnit (`kAudioUnitSubType_DefaultOutput`) outputting non-interleaved Float32 stereo directly to the active default HAL device:

- **64-voice polyphonic mixer (`PolyphonicMixer`)**: Linear fractional resampling adapts samples smoothly on rate changes or pitch jitter.
- **RT-safe stereo early reflection (`room_resonance`)**: A preallocated 4096-frame stereo delay ring (`std::array<float, 4096>`) synthesizes three prime-spaced early desk reflections (~3.1 ms, 6.7 ms, 11.3 ms scaled by sample rate) with one-pole damping and clean silent-tail detection.
- **RT-safe ~140 Hz low-cut HPF (`low_cut_enabled`) & ~2.8 kHz media presence boost**: Optional 1-pole high-pass filter removes low-frequency desk boom, while automatic media playback detection applies `media_boost_enabled` gain (`media_boost_db`, default `+12 dB`) and a smoothed ~2.8 kHz high-shelf presence lift (strictly respecting `0%` volume silence) so keystrokes remain clear over music.
- **Chunked mono/interleaved fallback & de-clicked voice stealing**: Processes arbitrary `inNumberFrames` slices safely without buffer overrun or silent drops, and hands off saturated 64-voice slots cleanly via short residual crossfade attenuation.
- **Bounded soft limiting**: Summed stereo output passes through `tanhf(scaled * 0.9f)` so intense multi-key bursts stay bounded without digital clipping.
- **Wait-free sound bank swapping**: Changing sound packs publishes an immutable `SoundBank` via atomic pointer store and reclaims retired banks safely using `render_epoch_` coordination after the render thread advances.

## 4. Lifecycle, Smart Auto-Mute Context, Hot-Reload & UI (`Threads 3 & 4`)

- **Auto-Idle AudioUnit Suspension & HAL Recovery**: The RT callback tracks consecutive silent frames (including reflection decay); when silence exceeds `idle_timeout_ms` (default `15000 ms`), a non-blocking pipe wakes the Audio Lifecycle thread to call `AudioOutputUnitStop()`, lowering idle CPU usage near zero. When other apps are already playing (`kAudioDevicePropertyDeviceIsRunningSomewhere != 0`) or hold Hog Mode, `MacOSAudioBackend` preserves the active hardware buffer frame size instead of forcing 128 frames, listens to `kAudioDevicePropertyBufferFrameSize`, `kAudioDevicePropertyStreamConfiguration`, `kAudioDevicePropertyHogMode`, and `kAudioHardwarePropertyServiceRestarted`, and retries `DefaultOutput` startup/reconfiguration with exponential backoff on transient HAL transitions.
- **Built-in Speaker, HAL Device UID Profiles, Active Mic & Media Playback Detection**:
  - `MacOSAudioBackend` queries CoreAudio persistent `kAudioDevicePropertyDeviceUID` (`AudioDeviceInfo::uid`), `kAudioDevicePropertyTransportType`, and `kAudioDevicePropertyDataSource` (`ispk` `0x6973706B` vs `hdpn` `0x6864706E`) with HAL property listeners so detaching headphones notifies the daemon (`mute_on_builtin_speaker`) and `remember_device_profiles` can automatically save/restore volume, `low_cut_enabled`, and active sound pack per output device.
  - `MacOSContextMonitor` enumerates CoreAudio input devices (`kAudioDevicePropertyScopeInput`) for `mute_on_mic_active` and observes CoreAudio Process Objects (`kAudioHardwarePropertyProcessObjectList` / `kAudioProcessPropertyIsRunningOutput`) excluding its own PID so external media playback enables `media_boost_enabled` with instant attack and 1200 ms hysteresis release. External physical keyboards are never auto-muted.
- **Privacy-Preserving Per-App Rules & Hot-Reload**:
  - `MacOSContextMonitor` observes `NSWorkspaceDidActivateApplicationNotification`, inspecting **only** `bundleIdentifier` to evaluate `app_rules` (either muting or temporarily switching `effective_pack_` without mutating saved defaults).
  - `MacOSConfigWatcher` watches the config parent directory via `DISPATCH_SOURCE_TYPE_VNODE` (250 ms debounce, self-save suppression) so external `config.json` edits apply live.
- **Localized 3-Tab UI, Memory-Only Stats & Power Hooks**: Main `NSApplication` runloop drives the localized (`EN`/`KO`) `NSStatusItem` volume-slider + optional stats menu, 3-tab `MacOSPreferencesWindow` (Audio & Device, Automation & Hotkeys with GUI App Rules editor and interactive `NSEvent` Hotkey Recorder, Stats & Updates), explicit-click GitHub release check, `SMAppService` Launch at Login, and `NSWorkspaceWillSleep`/`DidWake` power hooks. `SessionStats` maintains total keystrokes, rolling 60 s WPM, peak WPM, and per-pack counts strictly in RAM.
- **Singleton & Control IPC**:
  - **macOS**: `flock` lock file and POSIX `AF_UNIX` socket under `~/Library/Application Support/typewriterd/run/`.
  - **Windows**: Per-user Named Mutex (`Local\TypewriterDaemon_*`) and owner-DACL Named Pipe (`PIPE_REJECT_REMOTE_CLIENTS`) mapped from `%LOCALAPPDATA%\typewriterd\run\control.sock`.
  - Both platforms share the exact same OS-independent `DaemonRuntime` (`src/daemon/daemon_runtime.cpp`) and JSON control protocol powering `typewriterctl` (`status`, `stats`, `packs`, `set`, `import-pack`, `pack`, `volume`, `reload`, `shutdown`). See [porting-guide.md](porting-guide.md) for platform adapter contracts across macOS, Windows (`RawInput` + WASAPI), and Linux (`evdev` + PipeWire).

## Privacy Guarantees

- Inspects hardware keycodes, action states (`down` / `up` / `repeat`), and frontmost application bundle identifiers only.
- Never calls `UCKeyTranslate`, IME composition APIs, window-title readers, or accessibility text APIs.
- Never writes typed keystrokes, timings, or key categories to disk.
- Opens `CGEventTap` with `.listenOnly` and `IOHIDManager` with `kIOHIDOptionsTypeNone` (non-seizing).
