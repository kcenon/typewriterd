![typewriterd cross-platform banner](docs/images/banner.svg)

# typewriterd

Low-latency, privacy-preserving background typewriter sound daemon for **macOS 13+** and **Windows 10/11 (`x64`)** written in C++20 with CMake.

[Releases](https://github.com/kcenon/typewriterd/releases) | [macOS Guide](docs/macos-guide.md) | [Windows Guide](docs/windows-guide.md) | [CLI Reference](docs/installation.md) | [Architecture](docs/architecture.md) | [Sound Packs & Config](docs/sound-packs.md) | [Porting Guide](docs/porting-guide.md) | [Changelog](CHANGELOG.md)

## Features

- **System-wide passive input observation & zero-restart recovery**:
  - **macOS**: Hybrid `CGEventTap` (`.listenOnly`) + `IOHIDManager` pipeline on a single high-priority `CFRunLoop` with automatic 2-second TCC permission recovery.
  - **Windows**: Passive `RawInput` (`RIDEV_INPUTSINK` on `HWND_MESSAGE`) with explicit key-hold repeat tracking, PS/2 extended key (`E0`/`E1`) separation, `0xFF` fake-Shift filtering, Korean `VK_HANGUL`/`VK_HANJA` coverage, and `RegisterHotKey` global shortcuts (zero admin privileges, zero privacy prompts, zero global keyboard hooks).
- **Smart Auto-Mute & context awareness**: Optional automatic mute on built-in internal speakers (`mute_on_builtin_speaker`), active microphone capture (`mute_on_mic_active`), or per-application rules using bundle ID (macOS) or `.exe`/UWP AUMID (Windows) (`app_rules`), plus configurable **Toggle Mute** (`Ctrl+Opt+Cmd+M` on macOS, `Ctrl+Alt+Shift+M` on Windows) and **Next Sound Pack** hotkeys. External physical keyboards are never auto-muted.
- **Full special-key coverage & 64-voice RT DSP**: Standard typing keys, Space, Return/Numpad Enter, Backspace, Forward Delete/Delete, Tab, Escape, Arrow/Navigation (`Insert`/`Apps`), `F1-F20` (`F1-F24` on Windows), Left/Right Shift/Ctrl/Opt-Alt/Cmd-Win, Caps Lock, macOS Fn/Globe, Windows `Hangul`/`Hanja`/`PrintScreen`/`ScrollLock`/`NumLock`/`Pause`, and Media keys -- rendered with cadence `velocity_dynamics`, non-repeating sample shuffle, `pitch_semitones` (`-6..+6` st), 1.4 kHz `tone_tilt` EQ, stereo `room_resonance`, ~140 Hz `low_cut_enabled` HPF, de-clicked voice stealing, and soft limiting.
- **16 built-in packs, favorites & per-device profiles**: Defaults to `"buckling"` (recorded IBM Model M WAV pack with automatic `buckling-dsp` fallback) plus 15 zero-dependency MIT physical synthesizers organized by switch category (`Buckling & Clicky`, `Typewriter`, `Tactile`, `Linear`, `Topre`), `*` `favorite_packs` pinning, outlier-resilient loudness normalization (`normalize_packs`), Mechvibes v1/v2 & Bucklespring `typewriterctl import-pack` (native macOS `ExtAudioFile` / Windows Media Foundation + optional `ffmpeg` `.ogg`), and `remember_device_profiles` keyed by CoreAudio HAL UID or WASAPI endpoint ID.
- **Media-aware auto-boost & audio coexistence**: Automatically applies `media_boost_enabled` (`+12 dB` default + ~2.8 kHz presence lift) when external media plays (CoreAudio Process Objects on macOS; peak-verified WASAPI `IAudioMeterInformation` on Windows), while gracefully coexisting with exclusive/hog mode and device hot-swaps.
- **Native EN/KO Tray/Menu Bar & 3-Tab Preferences**: Native AppKit menu bar + Preferences on macOS and DPI-aware Win32 system tray (with left-click Volume Flyout) + 3-tab Common Controls v6 Preferences on Windows, 1-click active-app rules, 6-keystroke **Typing Rhythm Preview**, interactive Hotkey Recorder, Launch at Login (`SMAppService` / `HKCU\...\Run`), explicit-click update check, automatic `config.json` hot-reload, and memory-only `SessionStats`.
- **Auto-Idle low-latency audio & privacy by design**: CoreAudio `DefaultOutput` (macOS) and event-driven WASAPI `IAudioClient3` + MMCSS `"Pro Audio"` (Windows) suspend automatically when silent; inspects hardware keycodes and active app IDs only, never translating characters or writing keystrokes to disk.

## Quick Install

Choose your platform guide for full installation steps, permissions, desktop controls, and packaging options:

### macOS 13+ (Universal `arm64` + `x86_64`) -- [Full macOS Guide](docs/macos-guide.md)

```bash
brew install --cask kcenon/tap/typewriterdaemon
```

Or download `TypewriterDaemon-<version>-macos-universal.dmg` / `.pkg` from [GitHub Releases](https://github.com/kcenon/typewriterd/releases), clear Gatekeeper quarantine (`xattr -dr com.apple.quarantine /Applications/TypewriterDaemon.app`), and enable **Input Monitoring** in System Settings.

### Windows 10/11 (`x64`) -- [Full Windows Guide](docs/windows-guide.md)

```powershell
# Recommended: Run the per-user Setup EXE from GitHub Releases (GUI or --silent)
.\TypewriterDaemon-0.5.0-windows-x64-setup.exe --silent

# Or via WinGet (once published to microsoft/winget-pkgs, or locally with --manifest)
winget install kcenon.TypewriterDaemon
```

Installs per-user without admin privileges or OS permission prompts into `%LOCALAPPDATA%\Programs\TypewriterDaemon`, adds `typewriterctl` to User `PATH`, configures Start Menu & Installed Apps (`uninstall.exe`), and starts in the system tray. A zero-install portable `.zip` is also available.

## Real-Time Architecture

![Cross-Platform Real-Time Audio Pipeline and Threading Architecture](docs/images/architecture.svg)

Both macOS and Windows share the portable `DaemonRuntime` (`src/daemon/daemon_runtime.cpp`), `KeyRouter`, wait-free 512-entry `SpscRingBuffer`, and 64-voice `PolyphonicMixer` -- feeding CoreAudio `DefaultOutput` on macOS and event-driven WASAPI Shared Mode (`IAudioClient3` + MMCSS `"Pro Audio"`) on Windows. See [docs/architecture.md](docs/architecture.md) for thread-by-thread details, IPC transports, and privacy guarantees.

## Sound Packs & Measured Acoustics

![Measured Acoustic Waveforms](docs/images/waveforms.svg)

`typewriterd` ships with authentic IBM Model M buckling-spring samples (`buckling`) plus fifteen zero-dependency MIT physical synthesizers (`buckling-dsp`, `typewriter`, `selectric`, `topre`, `topre-pbt`, `holy-panda`, `eg-oreo`, `eg-crystal-purple`, `cherry-brown`, `linear`, `mx-red`, `mx-black-pbt`, `mx-blue`, `alps-white`, `silent-tactile`), peak loudness normalization, and Mechvibes/Bucklespring `import-pack` conversion. See [docs/sound-packs.md](docs/sound-packs.md) for the full 23-slot schema and `config.json` reference.

## Quick Build & Test

### macOS (`clang++`, CMake 3.25+, Ninja)

```bash
cmake --preset macos-release && cmake --build --preset macos-release
ctest --preset macos-debug --output-on-failure
./scripts/package-release.sh
```

See [docs/macos-guide.md](docs/macos-guide.md#5-building-from-source-launchd-agent--packaging) for `macos-asan`, persistent local code signing (`setup-local-signing.sh`), `launchd` (`install-agent.sh`), and `notarytool` options.

### Windows (`Visual Studio 2022+`, CMake 3.25+)

```powershell
cmake --preset windows-release; cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\package-windows.ps1
```

See [docs/windows-guide.md](docs/windows-guide.md#5-building-from-source-agent-scripts--packaging) for `windows-debug`, `windows-asan`, `install-agent.ps1`, `-DspOnly`, WinGet manifest generation, and Authenticode `SIGN_PFX` signing.

## Quick CLI & Configuration

```bash
typewriterctl status
typewriterctl stats [--reset]
typewriterctl toggle | volume 75
typewriterctl packs | pack holy-panda
typewriterctl set pitch_semitones -1.5
typewriterctl set app_rule us.zoom.xos=mute   # Windows: Zoom.exe=mute
typewriterctl import-pack ~/Downloads/mechvibes-pack --name my-pack
typewriterctl test preview
```

- **macOS config**: `~/.config/typewriterd/config.json` (default hotkey: `"ctrl+opt+cmd+m"`)
- **Windows config**: `%APPDATA%\typewriterd\config.json` (default hotkey: `"ctrl+opt+shift+m"`)

See [docs/installation.md](docs/installation.md#2-typewriterctl-cli--daemon-flags-reference) for all `typewriterctl` commands & daemon flags, and [docs/sound-packs.md](docs/sound-packs.md#4-configuration-reference-configjson) for every `config.json` key.

## Documentation Map

| Guide | Scope |
| --- | --- |
| [docs/macos-guide.md](docs/macos-guide.md) | macOS 13+ Homebrew/DMG/PKG install, Input Monitoring TCC, Menu Bar, `launchd`, signing & packaging |
| [docs/windows-guide.md](docs/windows-guide.md) | Windows 10/11 Setup EXE, WinGet, portable ZIP, RawInput/UIPI, System Tray, `install-agent.ps1` & packaging |
| [docs/installation.md](docs/installation.md) | Cross-platform release table, OS comparison, and full `typewriterctl` / `typewriterd` CLI reference |
| [docs/architecture.md](docs/architecture.md) | Shared `DaemonRuntime`, threading model, DSP pipeline, HAL/WASAPI backends, IPC & privacy guarantees |
| [docs/sound-packs.md](docs/sound-packs.md) | All 16 built-in packs, Mechvibes/Bucklespring `import-pack`, `pack.json`, and `config.json` reference |
| [docs/porting-guide.md](docs/porting-guide.md) | Platform interface contracts (`include/typewriter/platform/`) and Linux (`evdev` + PipeWire) blueprint |
| [CHANGELOG.md](CHANGELOG.md) | Release history (`v0.1.0` through `v0.5.0`) |

## License

- Source code in this repository is licensed under the **MIT License** (see [LICENSE](LICENSE)).
- The optional recorded IBM Model M WAV pack installed from upstream [`zevv/bucklespring`](https://github.com/zevv/bucklespring) (or bundled inside standard release packages) is governed by the **GNU General Public License v2.0 (GPL-2.0)**; use `./scripts/package-release.sh --dsp-only` (macOS) or `.\scripts\package-windows.ps1 -DspOnly` / `.\scripts\install-agent.ps1 -DspOnly` (Windows) for a pure MIT + built-in DSP distribution without external WAV samples.
