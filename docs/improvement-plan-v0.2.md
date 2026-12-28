# typewriterd v0.2.0 Improvement Proposal & Implementation Plan

> **Status**: Historical design & implementation plan shipped in `v0.2.0`. For the current macOS + Windows architecture and `v0.5.0` release notes, see [architecture.md](architecture.md) and [CHANGELOG.md](../CHANGELOG.md).

## Executive Summary

`typewriterd` v0.1.0 established a low-latency, privacy-preserving keystroke audio pipeline (`CGEventTap` + `IOHIDManager` -> wait-free `SpscRingBuffer` -> 64-voice RT `PolyphonicMixer` -> CoreAudio `DefaultOutput` with Auto-Idle) and universal macOS packaging.

Version `0.2.0` transforms `typewriterd` from a foundational audio daemon into a context-aware, richly configurable desktop companion across four engineering pillars.

---

## Pillar 1: Smart Auto-Mute & Context Awareness

### Problem Statement
- When headphones detach, output falls back to built-in MacBook speakers, unexpectedly broadcasting typing clicks in public spaces.
- Video calls (Zoom, Meet, Slack Huddle) or voice recordings conflict with audible mechanical keystrokes.
- Users want different acoustic profiles (or automatic mute) depending on the focused application (e.g., silent in DAWs/meetings, vintage typewriter in writing apps).
- Manual muting requires opening the menu bar or running `typewriterctl toggle`.

### Proposed Design
1. **Built-in Speaker Auto-Mute (`mute_on_builtin_speaker`)**:
   - Inspect CoreAudio HAL `kAudioDevicePropertyTransportType` and `kAudioDevicePropertyDataSource` (`0x6973706B` `ispk` vs `0x6864706E` `hdpn`) on `kAudioDevicePropertyScopeOutput`.
   - Attach a HAL listener for `kAudioDevicePropertyDataSource` alongside sample-rate and device-alive listeners.
   - Automatically mute when active output is internal built-in speakers (`is_builtin_speaker == true`), restoring playback immediately when headphones, USB DACs, or AirPods reconnect.
2. **Active Microphone Auto-Mute (`mute_on_mic_active`)**:
   - Monitor CoreAudio input devices (`kAudioDevicePropertyStreams` on `kAudioDevicePropertyScopeInput` + `kAudioDevicePropertyDeviceIsRunningSomewhere`) on a dedicated serial dispatch queue.
   - Automatically mute while any microphone input stream is running and resume cleanly when calls finish.
3. **Privacy-Preserving Per-App Rules (`app_rules`)**:
   - Observe `NSWorkspaceDidActivateApplicationNotification`, reading **only** `bundleIdentifier` (never window titles, AX trees, or text content).
   - Match exact bundle IDs or longest `prefix.*` wildcard patterns (e.g., `"us.zoom.xos": "mute"`, `"com.apple.Notes": "typewriter"`) via `evaluate_app_rule()`.
   - Temporarily switch `effective_pack_` for matched apps without overwriting the user's configured default `pack_name`.
4. **Global Mute Hotkey (`Ctrl+Opt+Cmd+M`, `toggle_hotkey_enabled`)**:
   - Recognized directly inside `CGEventTap` (`kVK_ANSI_M` with Control + Option + Command and no Shift), toggling manual pause immediately without triggering a keypress sound.
5. **Separated Manual vs. Automatic Mute State**:
   - Track manual `paused_` independently from `AutoMuteReason` (`None`, `SecureInput`, `BuiltinSpeaker`, `MicActive`, `AppRule`), combining into a single `effective_muted_` relaxed atomic checked on the RT hot path.

---

## Pillar 2: Audio Engine Realism & Ecosystem

### Proposed Design
1. **Typing Cadence Velocity Dynamics (`velocity_dynamics`)**:
   - Track inter-keystroke interval `dt_ms` across non-synthetic `KeyDown` events in `KeyRouter`.
   - Scale output gain (`~0.92..1.10`) and subtle pitch brightness (`~0.985..1.018`) based on typing rhythm and `cfg.velocity_dynamics`.
2. **RT-Safe Stereo Early Reflection / Desk Resonance (`room_resonance`)**:
   - Preallocate fixed-size `std::array<float, 2048>` stereo circular delay buffers inside `PolyphonicMixer` (zero heap allocations, zero locks).
   - Tap three prime-spaced early reflections (~3.1 ms, 6.7 ms, 11.3 ms scaled by sample rate) with cross-channel diffusion and one-pole low-pass damping before soft limiting (`tanhf`).
   - Account for wet decay tail when tracking `silent_frames_` so Auto-Idle triggers cleanly after reflections fade.
3. **Three New Built-In Switch Presets (`typewriter_synth`)**:
   - `"topre"`: damped electro-capacitive rubber dome + upstroke thock.
   - `"linear"`: smooth creamy low-mid bottom-out + subtle PBT top-out.
   - `"mx-blue"`: crisp dual-stage click jacket snap + housing click.
   - Full `kTotalSoundSlots` coverage, bounded `[-1.0, 1.0]`, zero NaN/Inf.
4. **Automatic Sound Pack Loudness Normalization (`normalize_packs`)**:
   - Peak-normalize loaded pack buffers toward `-2.85 dBFS` (`0.72f` target, clamped gain `0.25x..4.0x`, excluding `margin_bell`) in `load_sound_pack()`.
5. **External Pack Importer (`pack_importer` + `typewriterctl import-pack`)**:
   - Import **Mechvibes** packs (`config.json` single-sprite `[offset_ms, duration_ms]` slicing via WAV/CoreAudio `ExtAudioFile` decoder, or `"multi"` per-key files) and **Bucklespring** numbered WAV directories (`XX-1.wav`, `XX-0.wav`).
   - Validate safe relative paths (`..` rejected) and generate complete `pack.json` manifests.
6. **Live Config Hot-Reload (`MacOSConfigWatcher`)**:
   - Watch the `config.json` parent directory via `DISPATCH_SOURCE_TYPE_VNODE` with 250 ms debounce and timestamp checking, suppressing loopback notifications on self-saves.

---

## Pillar 3: Native macOS UX & Localization

### Proposed Design
1. **Menu Bar Continuous Volume Slider & Expanded Submenus**:
   - Embed a custom `NSSlider` `NSView` inside the `NSMenu` dropdown updating volume smoothly in real time without closing the menu.
   - Expose all 6 built-in presets plus custom packs, and add a dedicated `Smart Auto-Mute >` submenu showing current speaker/mic/app context.
2. **Programmatic AppKit Preferences Window**:
   - Native `NSWindow` (`MacOSPreferencesWindow`) exposing Sound Pack selection, sliders for Volume, Key-Up Gain, Auto-Repeat Hz, Stereo Pan, Velocity Dynamics, and Room Resonance, Margin Bell controls, Auto-Idle timeout, Smart Auto-Mute toggles, Packs Folder shortcut, and Update Check.
3. **Explicit On-Demand Update Check**:
   - Query `https://api.github.com/repos/kcenon/typewriterd/releases/latest` only when explicitly clicked by the user (zero telemetry, zero background polling).
4. **Bilingual English / Korean Localization (`macos_l10n`)**:
   - Detect preferred macOS UI locale (`ko*`) and localize menu bar and Preferences UI strings cleanly using pure-ASCII `\uXXXX` escapes in source.
5. **Extended CLI & Live IPC (`typewriterctl`)**:
   - Add `typewriterctl packs`, `typewriterctl set <key> <value>` (including `app_rule`), and `typewriterctl import-pack <source-dir> [--name <pack>] [--packs-dir <dir>]`.

---

## Pillar 4: CI Path Optimization, Packaging & Release v0.2.0

### Proposed Design
1. **GitHub Actions CI Fast Pathing (`.github/workflows/ci.yml`)**:
   - Add fast `ubuntu-latest` `docs-and-scripts` job (shell syntax checks, ASCII validation, Markdown link integrity) and `detect-changes` job.
   - Run `macos-build-and-test` automatically on pushes and PRs that touch code/build/packaging paths, eliminating unnecessary `macos-latest` queue waits on documentation PRs.
2. **Homebrew Cask Packaging (`packaging/homebrew/typewriterdaemon.rb`)**:
   - Add Cask formula and `scripts/generate-homebrew-cask.sh` helper reading checksums directly from `dist/SHA256SUMS.txt`.
3. **Version `0.2.0` & Refreshed Visual Documentation**:
   - Bump `CMakeLists.txt` version to `0.2.0`, refresh `docs/images/{banner,architecture,menubar-guide}.png`, and update `README.md`, `docs/architecture.md`, `docs/installation.md`, and `docs/sound-packs.md`.

---

## Implementation Phases & Verification Criteria

| Phase | Scope | Verification Gate |
| --- | --- | --- |
| Phase 1 | Branch + `docs/improvement-plan-v0.2.md` | Clean git branch & docs review |
| Phase 2 | Core config, velocity, room resonance, 3 presets, normalization, pack importer | `macos-debug` + `macos-asan` unit tests passing, zero warnings |
| Phase 3 | macOS HAL speaker/mic/app context monitor, hotkey, vnode config watcher | `macos-debug` + `macos-asan` build & tests passing |
| Phase 4 | Localization, menu bar slider, Preferences UI, update check, daemon wiring, CLI | `macos-debug` + `macos-asan` passing |
| Phase 5 | CI optimization, Homebrew Cask, `v0.2.0` bump, rendered visual docs | Visual `read_file` PNG check, ASCII/link check, `bash -n` |
| Phase 6 | Universal build (`arm64`+`x86_64`), isolated IPC + audio smoke test, PR, CI, merge | All `gh pr checks` green, squash-merged to `main` |
