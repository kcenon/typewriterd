# typewriterd v0.3.0 Improvement Proposal & Implementation Plan

> **Status**: Historical design & implementation plan shipped in `v0.3.0`. For the current macOS + Windows architecture and `v0.5.0` release notes, see [architecture.md](architecture.md) and [CHANGELOG.md](../CHANGELOG.md).

## Scope Overview

Building on the v0.2.0 smart auto-mute, DSP realism, and native UI foundation, **v0.3.0** eliminates manual restart friction on macOS permissions, completes full graphical configuration inside a 3-tab Preferences UI, introduces per-device audio profiles and low-cut DSP shaping, and automates releases alongside a dedicated `kcenon/homebrew-tap`.

> **Explicit Scope Boundary**: External physical keyboards continue to play typewriter audio normally alongside built-in laptop keyboards. No automatic muting on external HID keyboards is introduced.

---

## Pillar 1: Zero-Restart Permission Auto-Recovery & Persistent Local Signing

1. **Non-Blocking Input Backend Startup & Automatic Tap Attachment**:
   - Refactor `MacOSInputBackend::Impl` into explicit `attach_taps()` and `detach_taps()` helpers so the daemon runloop remains alive even if `CGPreflightListenEventAccess()` initially returns `false`.
   - Poll `CGPreflightListenEventAccess()` and `IOHIDCheckAccess(kIOHIDRequestTypeListenEvent)` every 2.0 seconds inside `secure_timer_callback`: when access transitions from missing to granted, immediately attach `CGEventTap` + `IOHIDManager` and notify listeners (`on_permissions_changed`) without requiring `launchctl kickstart`.
2. **Local Persistent Signing Setup Helper (`scripts/setup-local-signing.sh`)**:
   - Eliminates repeated TCC `ListenEvent` resets across local ad-hoc rebuilds by creating/importing a self-signed RSA-2048 `TypewriterDaemon Local` code-signing certificate in the login keychain (auto-detected by `scripts/sign-bundle.sh`).

---

## Pillar 2: Core Models, Custom Hotkey Parser, Low-Cut DSP & Session Stats (`typewriter_core`)

1. **Configurable Global Hotkeys (`HotkeySpec`)**:
   - Platform-independent `hotkey.hpp/.cpp` parser & formatter supporting two customizable bindings (`toggle_hotkey` defaulting to `"ctrl+opt+cmd+m"`, and optional `next_pack_hotkey` for cycling active sound packs).
   - Translated into packed `std::atomic<uint64_t>` masks on `MacOSInputBackend` for zero-lock detection inside `CGEventTap`.
2. **RT-Safe Low-Cut Filter (~140 Hz HPF)**:
   - One-pole high-pass filter (`low_cut_enabled`) inside `PolyphonicMixer::render()` with zero heap allocations and clean idle denormal flushing to tame resonant desk/laptop speaker boom.
3. **Output Device UID & Per-Device Audio Profiles**:
   - Capture `kAudioDevicePropertyDeviceUID` in `AudioDeviceInfo::uid`.
   - Store and auto-restore `DeviceAudioProfile { volume, room_resonance, low_cut_enabled }` per output device (`remember_device_profiles = true`) when switching between headphones, AirPods, USB DACs, and internal speakers.
4. **In-Memory Privacy-Preserving Session Statistics (`SessionStats`)**:
   - Lock-free `SpscRingBuffer` producer on `KeyDown` timestamps + pack index only (never characters, never physical keycodes, never persisted to disk), computing total session keystrokes, rolling 60-second WPM, peak WPM, and per-pack usage counts.

---

## Pillar 3: 3-Tab Preferences UI, App Rules GUI, Hotkey Recorder & CLI

1. **Structured 3-Tab Native AppKit Window (`MacOSPreferencesWindow`)**:
   - **Tab 1 - Audio & Device**: Sound Pack, Master Volume, Key-Up, Auto-Repeat, Stereo Pan, Velocity Dynamics, Room Resonance, Low-Cut (~140 Hz), Per-Device Profile Memory + active output label, Normalization, Margin Bell, Auto-Idle.
   - **Tab 2 - Smart Rules & Hotkeys**: Built-in Speaker & Active Mic auto-mute checkboxes; graphical **App Rules Editor** (running GUI app picker, wildcard `prefix*` editor, `mute`/pack action, Add/Remove list); interactive **Hotkey Recorder** (`NSEvent` local monitor with clean teardown) for Toggle Mute & Next Pack.
   - **Tab 3 - Session & Updates**: Live Session Stats readout + Reset button, Show in Menu Bar toggle, Open Packs Folder, Reload Config, Check for Updates.
2. **Menu Bar & EN/KO Localization**:
   - Optional 1-line Session Stats readout in the dropdown, dynamic hotkey shortcut glyph on Pause/Resume, and full English/Korean (`\uXXXX`) translation coverage.
3. **CLI Extensions (`typewriterctl`)**:
   - `typewriterctl stats [--reset]`, plus live `set` keys for `low_cut_enabled`, `remember_device_profiles`, `toggle_hotkey`, `next_pack_hotkey`, and `show_session_stats`.

---

## Pillar 4: Automated Releases, Homebrew Tap & Cross-Platform Porting Guide

1. **Automated Tag Release Workflow (`.github/workflows/release.yml`)**:
   - Triggers on `v*.*.*` tags (or manual dispatch), verifies tests, runs `package-release.sh --arch universal`, updates `packaging/homebrew/typewriterdaemon.rb`, publishes GitHub Release assets + `SHA256SUMS.txt`, and supports automated `kcenon/homebrew-tap` updates.
2. **Dedicated Public Homebrew Tap (`github.com/kcenon/homebrew-tap`)**:
   - Publishes `Casks/typewriterdaemon.rb` pinned to verified release SHA-256 so users install via `brew install --cask kcenon/tap/typewriterdaemon`.
3. **Cross-Platform Architecture Guide (`docs/porting-guide.md`)**:
   - Documents the clean boundary between OS-independent `typewriter_core` and platform backends (`IInputBackend`, `IAudioBackend`, `IPowerMonitor`) for future Linux (`evdev` + PipeWire) and Windows (`RawInput` + WASAPI) ports.
