# Architecture & Threading Model

`typewriterd` is engineered around strict real-time audio safety: keystroke detection runs in a hybrid input thread, events cross into a lock-free ring buffer, and CoreAudio renders polyphonic voices with zero heap allocations and zero locks on the audio callback thread.

![Real-Time Audio Pipeline and Threading Architecture](images/architecture.png)

## 1. Hybrid Input Pipeline (`Thread 1`)

A single high-priority `CFRunLoop` (`QOS_CLASS_USER_INTERACTIVE`) listens passively to two complementary macOS input subsystems:

| Key / Signal Group | Primary Source | Notes |
| --- | --- | --- |
| Typing keys, Space, Return, Backspace, Tab, Escape, Arrows | `CGEventTap` (`.listenOnly`) | Passive listener; never injects delays or drops OS keystrokes |
| Shift, Control, Option, Command (L/R) | `CGEventTap` (`kCGEventFlagsChanged`) | Tracks simultaneous modifier bitmasks accurately across multi-key holds |
| Caps Lock (including fast IME switching taps) | `CGEventTap` + `IOHIDManager` | `IOHIDManager` captures short Caps Lock taps omitted by some apps |
| Fn / Globe, Volume, Brightness, Playback (`NX_SYSDEFINED`) | `IOHIDManager` (`kIOHIDOptionsTypeNone`) + `CGEventTap` | Handles AppleVendorTopCase Fn (`0xFF/0x03`), Consumer Globe (`0x0C/0x029D`), and media keys |
| Secure Password Fields | 500 ms timer (`IsSecureEventInputEnabled()`) | Automatically mutes keystroke audio whenever Secure Event Input is active |

### Deduplication & Routing (`KeyRouter`)

Because both `CGEventTap` and `IOHIDManager` can observe the same physical keypress within a few milliseconds:

1. Platform adapters map both CG virtual keycodes and HID usage pages/usages onto aligned `physical_id` values (`src/platform/macos/macos_keycode_map.cpp`).
2. `KeyRouter` applies a **15 ms deduplication window** (`kDedupWindowNs`) per `(physical_id, action)` so dual-reported presses trigger once.
3. Repeated hold events follow `auto_repeat_enabled`, `auto_repeat_gain`, and `max_repeat_hz` rate limiting.
4. Variant selection avoids the "machine-gun effect" using round-robin sample rotation plus subtle pitch jitter (`+/-3%`), while `stereo_pan_strength` pans keys across left/right output channels based on physical keyboard column.

## 2. Wait-Free Ring Bridge

`KeyRouter` emits a compact 16-byte trivially copyable `SoundTrigger` struct into `SpscRingBuffer<SoundTrigger, 512>`:

- Single-producer, single-consumer lock-free circular queue (`include/typewriter/core/spsc_ring_buffer.hpp`).
- Producer and consumer indices use `alignas(64)` cache-line isolation and `acquire`/`release` memory ordering.
- Excess bursts increment `triggers_dropped` atomically without blocking input handling or CoreAudio callbacks.

## 3. CoreAudio Real-Time Render Callback (`Thread 2`)

`MacOSAudioBackend` configures an AudioUnit (`kAudioUnitSubType_DefaultOutput`) outputting non-interleaved Float32 stereo directly to the active default HAL device:

- **64-voice polyphonic mixer (`PolyphonicMixer`)**: Linear fractional resampling adapts samples smoothly on rate changes or pitch jitter.
- **De-clicked voice stealing**: When all 64 voices are saturated, the oldest voice hands off cleanly via short linear residual crossfade attenuation rather than truncating abruptly.
- **Bounded soft limiting**: Summed stereo output passes through `tanhf(scaled * 0.9f)` so intense multi-key bursts stay bounded without digital clipping.
- **Wait-free sound bank swapping**: Changing sound packs publishes an immutable `SoundBank` via atomic pointer store and reclaims retired banks safely using `render_epoch_` coordination after the render thread advances.

## 4. Lifecycle, Power & IPC (`Threads 3 & 4`)

- **Auto-Idle AudioUnit Suspension**: The RT callback tracks consecutive silent buffers; when silence exceeds `idle_timeout_ms` (default `15000 ms`), a non-blocking pipe wakes the Audio Lifecycle thread to call `AudioOutputUnitStop()`, lowering idle CPU usage near zero. On the next trigger, `reset_silent_frames()` and a non-blocking wake byte restart output immediately.
- **HAL Hot-Swap Listeners**: Changing output routes (Speakers, Headphones, USB DAC, AirPods) or hardware sample rates automatically re-resamples active sound packs and rebinds the AudioUnit stream format.
- **Sleep / Wake Integration**: `MacOSPowerMonitor` observes `NSWorkspaceWillSleepNotification` and `NSWorkspaceDidWakeNotification` to clear lingering voices and resynchronize audio output on wake.
- **Singleton & Control Socket**: An `flock` lock file and POSIX `AF_UNIX` socket under `~/Library/Application Support/typewriterd/run/` prevent duplicate daemons and power `typewriterctl` commands.

## Privacy Guarantees

- Inspects hardware keycodes and action states (`down` / `up` / `repeat`) only.
- Never calls `UCKeyTranslate`, IME composition APIs, or accessibility text readers.
- Never writes typed keystrokes, timings, or key categories to disk.
- Opens `CGEventTap` with `.listenOnly` and `IOHIDManager` with `kIOHIDOptionsTypeNone` (non-seizing).
