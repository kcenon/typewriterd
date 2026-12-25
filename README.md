![typewriterd banner](docs/images/banner.png)

# typewriterd

Low-latency, privacy-preserving macOS background typewriter sound daemon written in C++20 and Objective-C++ with CMake.

[Releases](https://github.com/kcenon/typewriterd/releases) | [Installation Guide](docs/installation.md) | [Architecture](docs/architecture.md) | [Sound Packs & Config](docs/sound-packs.md) | [Porting Guide](docs/porting-guide.md) | [v0.3.0 Roadmap](docs/improvement-plan-v0.3.md)

## Features

- **System-wide input observation & zero-restart TCC recovery**: Captures keystrokes across all macOS applications using a hybrid `CGEventTap` (`.listenOnly`) + `IOHIDManager` pipeline on a single high-priority `CFRunLoop`. If Input Monitoring permission is initially missing, the daemon polls every 2 seconds and attaches listeners automatically as soon as granted without requiring a restart.
- **Smart Auto-Mute & context awareness**: Optional automatic mute when output falls back to internal MacBook speakers (`mute_on_builtin_speaker`), when any microphone input stream becomes active (`mute_on_mic_active`), or per-application using privacy-preserving bundle ID matching (`app_rules`), plus configurable global **Toggle Mute** (`Ctrl+Opt+Cmd+M` by default) and **Next Sound Pack** hotkeys. External physical keyboards are never auto-muted and continue playing normally.
- **Full special-key & repeat coverage**:
  - Standard typing keys, Space, Return/Numpad Enter, Backspace, Forward Delete, Tab, Escape, Arrow/Navigation keys, F1-F20.
  - Left/Right Shift, Control, Option, Command (accurate bitmask state tracking when multiple modifiers are held simultaneously).
  - Caps Lock (including Korean/English input-switching short taps), Fn/Globe (`AppleVendorTopCase` / Consumer `0x029D`), Media Volume/Playback/Brightness (`NX_SYSDEFINED` + Consumer HID).
  - Rapid multi-key rollover (64-voice polyphonic mixer with soft limiting, de-clicked voice stealing, cadence `velocity_dynamics`, non-repeating sample shuffle, global `pitch_semitones` (`-6..+6` st) & 1.4 kHz `tone_tilt` warmth/brightness EQ, RT-safe stereo `room_resonance`, and toggleable ~140 Hz `low_cut_enabled` desk-rumble HPF).
- **Per-device audio profiles, favorites & sound packs**: Defaults to `"buckling"` (recorded IBM Model M WAV pack with automatic `buckling-dsp` fallback), alongside 15 zero-dependency MIT built-in physical synthesizers organized by switch category (`Buckling & Clicky`, `Typewriter`, `Tactile`, `Linear`, `Topre`) plus `*` `favorite_packs` pinning and cycling, outlier-resilient loudness normalization (`normalize_packs`), Mechvibes v1/v2 & Bucklespring `typewriterctl import-pack` (plus optional `ffmpeg` `.ogg` fallback), and `remember_device_profiles` storing per-device `pack_name`, `pitch_semitones`, `tone_tilt`, `volume`, and `low_cut_enabled` keyed by CoreAudio HAL device UID.
- **Media-aware auto-boost & CoreAudio coexistence**: Detects active third-party media playback (Apple Music, Spotify, browsers, etc.) via CoreAudio Process Object listeners without extra permissions, automatically applying `media_boost_enabled` (`+12 dB` default via `media_boost_db`) and a ~2.8 kHz click presence boost while music plays and smoothing back down when idle. Never clobbers active audio device buffer sizes, handles HAL stream/buffer/service-restart/hog-mode events, and retries `DefaultOutput` initialization automatically.
- **3-tab Native Preferences UI, EN/KO Menu Bar & 1-click Rules**: Includes `AppIcon.icns`, continuous inline volume slider, categorized `Sound Pack` submenu with Favorites toggle, 1-click **Mute Active App** / **Use Current Pack for Active App** toggles under Smart Auto-Mute, 6-keystroke **Typing Rhythm Preview**, GUI **Import Pack...** folder picker, Pitch/Tone sliders inside the 3-tab AppKit Preferences window (`Cmd+,`), interactive Hotkey Recorder, `SMAppService` Launch at Login, automatic English/Korean localization, explicit-click update check, and automatic `config.json` hot-reload. Memory-only `SessionStats` (`typewriterctl stats`) track keystrokes and rolling 60s WPM without writing keystrokes to disk.
- **Auto-Idle CoreAudio lifecycle**: Uses `kAudioUnitSubType_DefaultOutput` with HAL hot-swap listeners (speakers, headphones, USB DAC, AirPods) and suspends audio hardware automatically after idle timeout so idle CPU stays near zero.
- **Privacy by design**: Inspects only hardware key codes, action types (`down`/`up`/`repeat`), and frontmost application bundle identifiers. Never calls character/Unicode translation APIs, never logs keystrokes, and never seizes HID devices.

## Quick Setup & Menu Bar Guide

![Quick Setup Flow](docs/images/setup-flow.png)

![macOS Menu Bar and CLI Control Guide](docs/images/menubar-guide.png)

See [docs/installation.md](docs/installation.md) for prebuilt `.dmg`/`.pkg` downloads, unsigned Gatekeeper quarantine clearance (`xattr -dr com.apple.quarantine`), Input Monitoring TCC setup, `SMAppService` Launch at Login, and complete CLI reference.

## Real-Time Architecture

![Real-Time Audio Pipeline and Threading Architecture](docs/images/architecture.png)

Keystrokes are captured passively on a single `QOS_CLASS_USER_INTERACTIVE` runloop (`CGEventTap` + `IOHIDManager`), deduplicated across a 15 ms window in `KeyRouter` (with cadence velocity dynamics), passed across a wait-free 512-entry `SpscRingBuffer`, and mixed across 64 voices with stereo early reflections and soft limiting inside `PolyphonicMixer` directly in the CoreAudio render callback. See [docs/architecture.md](docs/architecture.md) for thread-by-thread details, HAL context monitors, and hot-reload architecture.

## Sound Packs & Measured Acoustics

![Measured Acoustic Waveforms](docs/images/waveforms.png)

`typewriterd` ships with authentic IBM Model M buckling-spring samples (`buckling`) plus fifteen zero-dependency MIT physical synthesizers (`buckling-dsp`, `typewriter`, `selectric`, `topre`, `topre-pbt`, `holy-panda`, `eg-oreo`, `eg-crystal-purple`, `cherry-brown`, `linear`, `mx-red`, `mx-black-pbt`, `mx-blue`, `alps-white`, `silent-tactile`), peak loudness normalization, and Mechvibes/Bucklespring `import-pack` conversion. See [docs/sound-packs.md](docs/sound-packs.md) for the full 23-slot schema and `config.json` reference.

## Build & Test

Requires macOS 13+ with Xcode Command Line Tools (`clang++`), `cmake`, and `ninja`.

```bash
# Debug build and unit tests
cmake --preset macos-debug
cmake --build --preset macos-debug
ctest --preset macos-debug --output-on-failure

# AddressSanitizer + UndefinedBehaviorSanitizer build and tests
cmake --preset macos-asan
cmake --build --preset macos-asan
ctest --preset macos-asan --output-on-failure

# Release build + bundle signing
cmake --preset macos-release
cmake --build --preset macos-release
./scripts/sign-bundle.sh build/macos-release/TypewriterDaemon.app
```

## Building Distributable Packages (`.dmg` / `.pkg` / `.zip`)

To build a self-contained **Universal macOS (`arm64` + `x86_64`)** distribution bundle embedding `typewriterctl`, `AppIcon.icns`, and the default IBM Model M sound pack:

```bash
./scripts/package-release.sh
```

This creates the following artifacts under `dist/`:
- `TypewriterDaemon-<version>-macos-universal.dmg` (drag-and-drop image to `/Applications`)
- `TypewriterDaemon-<version>-macos-universal.pkg` (installer placing `TypewriterDaemon.app` in `/Applications` and symlinking `/usr/local/bin/typewriterctl`)
- `TypewriterDaemon-<version>-macos-universal.zip` (portable zipped `.app` bundle)
- `SHA256SUMS.txt`

A Homebrew Tap and Cask manifest are provided for macOS installation:

```bash
brew install --cask kcenon/tap/typewriterdaemon
```

You can also inspect [`packaging/homebrew/typewriterdaemon.rb`](packaging/homebrew/typewriterdaemon.rb) directly or regenerate it from `dist/SHA256SUMS.txt` using `./scripts/generate-homebrew-cask.sh`.

Options & code-signing environment variables:
- `--arch arm64`: build Apple Silicon-only release packages.
- `--dsp-only`: omit the GPL-2.0 Model M WAV pack and ship strictly the zero-dependency built-in `buckling-dsp` synthesizer.
- `SIGN_IDENTITY="Developer ID Application: ..."` / `INSTALLER_SIGN_IDENTITY="Developer ID Installer: ..."`: sign app, DMG, and PKG with Hardened Runtime (`packaging/macos/entitlements.plist`).
- `NOTARY_PROFILE="<keychain-profile>"`: automatically submit and staple `.dmg` and `.pkg` via `xcrun notarytool` when `SIGN_IDENTITY` is set.

## Diagnostics & Local Run

```bash
# Check Input Monitoring and Secure Event Input status
./build/macos-release/TypewriterDaemon.app/Contents/MacOS/typewriterd --check-permissions

# Test CoreAudio burst playback and automatic idle suspend
./build/macos-release/TypewriterDaemon.app/Contents/MacOS/typewriterd --self-test-audio

# Run in foreground (logs categories/actions only if --debug-events is passed)
./build/macos-release/TypewriterDaemon.app/Contents/MacOS/typewriterd --foreground --debug-events
```

## Controlling the Daemon (`typewriterctl`)

```bash
typewriterctl status
typewriterctl stats [--reset]
typewriterctl pause
typewriterctl resume
typewriterctl toggle
typewriterctl volume 75
typewriterctl packs
typewriterctl pack buckling
typewriterctl pack topre
typewriterctl set low_cut_enabled on
typewriterctl set pitch_semitones -1.5
typewriterctl set tone_tilt 0.35
typewriterctl set favorite_packs buckling,eg-oreo,topre-pbt
typewriterctl set media_boost_enabled on
typewriterctl set media_boost_db 12
typewriterctl set remember_device_profiles on
typewriterctl set toggle_hotkey ctrl+opt+cmd+k
typewriterctl set next_pack_hotkey ctrl+opt+cmd+p
typewriterctl set mute_on_builtin_speaker on
typewriterctl set room_resonance 0.2
typewriterctl import-pack ~/Downloads/mechvibes-pack --name my-pack
typewriterctl reload
typewriterctl test preview
typewriterctl test return
typewriterctl test bell
typewriterctl shutdown
```

Add `--json` to print raw JSON responses or `--socket <path>` to target a custom socket.

### Installing Recorded IBM Model M Buckling Spring Samples

`install-agent.sh` automatically runs `scripts/install-buckling-pack.sh` when `~/.config/typewriterd/packs/buckling/pack.json` is not present. You can also run it directly:

```bash
./scripts/install-buckling-pack.sh
typewriterctl pack buckling
```

This downloads recorded IBM Model M `.wav` samples from upstream [`zevv/bucklespring`](https://github.com/zevv/bucklespring) into `~/.config/typewriterd/packs/buckling/` (those audio files are governed by upstream GPL-2.0, preserved at `~/.config/typewriterd/packs/buckling/LICENSE`). Without external files, `typewriterd` automatically uses the built-in `buckling-dsp` synthesizer.

## Configuration (`~/.config/typewriterd/config.json`)

```json
{
  "volume": 0.8,
  "pack_name": "buckling",
  "packs_dir": "~/.config/typewriterd/packs",
  "enabled": true,
  "key_up_enabled": true,
  "key_up_gain": 0.8,
  "auto_repeat_enabled": true,
  "auto_repeat_gain": 0.85,
  "max_repeat_hz": 35,
  "stereo_pan_strength": 0.5,
  "velocity_dynamics": 0.25,
  "room_resonance": 0.15,
  "pitch_semitones": 0.0,
  "tone_tilt": 0.0,
  "low_cut_enabled": false,
  "media_boost_enabled": true,
  "media_boost_db": 12,
  "normalize_packs": true,
  "remember_device_profiles": true,
  "device_profiles": {},
  "favorite_packs": [],
  "mute_on_builtin_speaker": false,
  "mute_on_mic_active": false,
  "toggle_hotkey_enabled": true,
  "toggle_hotkey": "ctrl+opt+cmd+m",
  "next_pack_hotkey": "",
  "show_session_stats": true,
  "margin_bell_mode": "off",
  "margin_bell_column": 72,
  "idle_timeout_ms": 15000,
  "preferred_buffer_frames": 128,
  "app_rules": {}
}
```

`margin_bell_mode` accepts `"off"`, `"on_return"`, or `"at_column"`.

## Custom Sound Packs (`~/.config/typewriterd/packs/<pack>/pack.json`)

```json
{
  "name": "vintage_royal",
  "normal": ["key1.wav", "key2.wav", "key3.wav"],
  "space": ["space.wav"],
  "return": ["return.wav"],
  "backspace": ["backspace.wav"],
  "modifier": ["shift.wav"],
  "key_up": ["keyup.wav"],
  "margin_bell": ["bell.wav"]
}
```

Any omitted key category automatically falls back to the built-in DSP typewriter synthesizer. WAV (16/24-bit PCM, 32-bit float) and macOS `ExtAudioFile` formats (`.caf`, `.aiff`, `.m4a`) are preloaded into memory at 48 kHz.

## Installing as a `launchd` Aqua Agent

### Persistent Code Signing (Recommended)

Ad-hoc signatures (`SIGN_IDENTITY="-"`) change CDHash on rebuild, requiring you to re-toggle Input Monitoring in System Settings after updates. Create and trust a 10-year local Code Signing certificate automatically with:

```bash
./scripts/setup-local-signing.sh
./scripts/install-agent.sh
```

`scripts/sign-bundle.sh` auto-detects `"TypewriterDaemon Local"` from your login keychain on every subsequent rebuild (`SIGN_IDENTITY="TypewriterDaemon Local"` can also be passed explicitly).

### Install & Uninstall

```bash
./scripts/install-agent.sh
./scripts/uninstall-agent.sh
```

After installing, grant **Input Monitoring** to `~/Applications/TypewriterDaemon.app` under **System Settings > Privacy & Security > Input Monitoring**, then restart the agent:

```bash
launchctl kickstart -k "gui/$(id -u)/com.kcenon.typewriterd"
```

## macOS Secure Event Input Limitation

When macOS **Secure Event Input** (`EnableSecureEventInput`) is active (for example in password fields, Touch ID prompts, `sudo` prompts, or Terminal's *Secure Keyboard Entry*), the operating system blocks all third-party `CGEventTap` and `IOHIDManager` keyboard callbacks by design. `typewriterd` automatically resets modifier state while Secure Input is active, reports `secure_input: true` in `typewriterctl status`, and resumes sound feedback immediately when normal input focus returns.

## License

- Source code in this repository is licensed under the **MIT License** (see [LICENSE](LICENSE)).
- The optional recorded IBM Model M WAV pack installed from upstream [`zevv/bucklespring`](https://github.com/zevv/bucklespring) (or bundled inside standard release packages) is governed by the **GNU General Public License v2.0 (GPL-2.0)**; use `./scripts/package-release.sh --dsp-only` for a pure MIT + built-in DSP distribution without external WAV samples.
