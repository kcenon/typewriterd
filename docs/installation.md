# Installation & Usage Guide

`typewriterd` ships for **macOS 13.0+ (Universal `arm64` + `x86_64`)** (`TypewriterDaemon.app` + `typewriterctl`) and **Windows 10/11 (`x64`)** (`typewriterd.exe` + `typewriterctl.exe`).

![Quick Setup Flow](images/setup-flow.png)

## 1. Install from Prebuilt Releases or Homebrew Cask

Prebuilt packages on the [GitHub Releases](https://github.com/kcenon/typewriterd/releases) page include the IBM Model M recorded WAV sound pack (`buckling`), built-in DSP synthesizers (`buckling-dsp`, `typewriter`, `topre`, `linear`, `mx-blue`), and universal binaries.

| Artifact | Contents | Notes |
| --- | --- | --- |
| `TypewriterDaemon-0.4.0-macos-universal.dmg` | `TypewriterDaemon.app` + `/Applications` drag link | Recommended for GUI installation |
| `TypewriterDaemon-0.4.0-macos-universal.pkg` | `TypewriterDaemon.app` + `/usr/local/bin/typewriterctl` symlink | Automated system install via `Installer.app` or `installer` CLI |
| `TypewriterDaemon-0.4.0-macos-universal.zip` | Portable `TypewriterDaemon.app` archive | Suitable for scripted deployment |
| `TypewriterDaemon-0.4.0-windows-x64-setup.exe` | Per-user Windows installer (`--silent` / `--uninstall` supported) | Installs to `%LOCALAPPDATA%\Programs\TypewriterDaemon`, Start Menu, PATH, and Add/Remove Programs |
| `TypewriterDaemon-0.4.0-windows-x64.zip` | Portable Windows `x64` binaries + sound pack | Extract anywhere and run `typewriterd.exe` |
| `kcenon.TypewriterDaemon.yaml` | WinGet singleton manifest | Matches `TypewriterDaemon-0.4.0-windows-x64-setup.exe` SHA-256 |
| `SHA256SUMS.txt` | Checksums for macOS and Windows release assets | Verify with `shasum -a 256 -c SHA256SUMS.txt` or `Get-FileHash` |

Install via the public Homebrew Tap (or from [`packaging/homebrew/typewriterdaemon.rb`](../packaging/homebrew/typewriterdaemon.rb) locally):

```bash
brew install --cask kcenon/tap/typewriterdaemon
```

### Quarantine Note for Unsigned Open-Source Builds

Standard GitHub release builds are ad-hoc signed without paid Apple Developer ID notarization. If macOS displays a Gatekeeper prompt on first open, clear the quarantine attribute after copying `TypewriterDaemon.app` into `/Applications`:

```bash
xattr -dr com.apple.quarantine /Applications/TypewriterDaemon.app
```

Verify release integrity beforehand if desired:

```bash
shasum -a 256 -c SHA256SUMS.txt --ignore-missing
```

## 2. Grant Input Monitoring Permission

`typewriterd` reads global key events strictly as a passive observer and requires macOS **Input Monitoring** consent:

1. Launch `/Applications/TypewriterDaemon.app`.
2. Click the keycap icon in the top macOS menu bar and choose **Grant Input Monitoring Permission...** (or open **System Settings > Privacy & Security > Input Monitoring**).
3. Enable the toggle for **TypewriterDaemon**. No restart is required: the running daemon polls every 2 seconds and attaches `CGEventTap` + `IOHIDManager` listeners automatically once access is granted.
4. Confirm both listeners report `granted`:

```bash
/Applications/TypewriterDaemon.app/Contents/MacOS/typewriterd --check-permissions
# Expected: CG=granted HID=granted
```

> **Tip**: If you upgrade from a local source build to a release package (or rebuild with ad-hoc signing where the CDHash changes) and macOS shows `CG=missing`, remove (`-`) **TypewriterDaemon.app** and re-add (`+`) it in Input Monitoring, or reset TCC once with `tccutil reset ListenEvent com.kcenon.typewriterd`. To preserve TCC approval across local rebuilds, generate a persistent local certificate via `./scripts/setup-local-signing.sh`.

## 3. Menu Bar Controls, Preferences UI & `typewriterctl`

![macOS Menu Bar and CLI Control Guide](images/menubar-guide.png)

Menu bar and Preferences UI strings localize automatically into **English** or **Korean** according to macOS system language settings.

### Menu Bar & Preferences Actions

| Menu Item | Action |
| --- | --- |
| Status Header | Displays version (`0.4.0`) and current state (`Active`, `Paused`, `Paused (Secure Input)`, `Muted (Built-in Speaker)`, `Muted (Mic Active)`, `Muted (App Rule)`, `Input Monitoring Required`, or `Disabled`), plus an inline re-add reminder when `CG=missing` |
| Session Stats Row | Optional 1-line summary (`Session: N keys | W WPM (peak P)`) synced live in memory when `show_session_stats` is enabled |
| **Pause Sound** / **Resume Sound** | Manually toggles playback and flushes active voices without overwriting automatic Smart Auto-Mute state; displays your configured `toggle_hotkey` |
| Inline **Volume** Slider | Smoothly adjusts master volume (`0%..100%`) directly inside the open menu without closing it |
| **Sound Pack >** | Groups all 16 out-of-the-box packs (`buckling` + 15 MIT DSP presets) and custom packs by category (`Favorites`, `Buckling & Clicky`, `Typewriter`, `Tactile`, `Linear`, `Topre`, `Custom Packs`), with 1-click favorite pinning |
| **Smart Auto-Mute >** | Toggles **Mute on Built-in Speaker**, **Mute When Mic Active**, **Global Mute Hotkey**, **Low-Cut (~140 Hz)**, **Auto-Boost During Music**, and 1-click **Mute Active App** / **Use Current Pack for Active App** rules (external keyboards are never auto-muted) |
| **Test Sound >** | Triggers synthetic **Typing Rhythm Preview** (6-stroke cadence), **Normal Key**, **Spacebar**, or **Return** sounds |
| **Preferences...** (`Cmd+,`) | Opens the 3-tab AppKit Preferences window: **Audio & Device** (Pack + Preview, Volume, Pitch Shift, Tone Balance, Low-Cut, Media Boost, Margin Bell, Auto-Idle, Pack Normalization, Per-Device Profiles), **Smart Rules & Hotkeys** (Smart Auto-Mute, GUI App Rules, Hotkey Recorders), and **Session & Updates** (live Stats, Reset, Update Check), plus **Open Packs Folder** & **Import Pack...** |
| **Launch at Login** | Toggles GUI login auto-start using `SMAppService` (macOS 13+) |
| **Input Monitoring Settings...** | Opens macOS Privacy & Security Input Monitoring settings |
| **Reload Configuration** | Re-reads `~/.config/typewriterd/config.json` and reloads the active sound pack (manual edits also hot-reload automatically within ~250 ms) |
| **Check for Updates...** | Explicitly queries the latest release tag on GitHub on user click only (no background polling) |
| **Quit TypewriterDaemon** (`Cmd+Q`) | Stops the background daemon cleanly |

Pass `--no-menubar` to launch `typewriterd` headlessly without adding a status bar icon.

### `typewriterctl` CLI Reference

```bash
typewriterctl status               # Human-readable daemon, context, audio, permission, and stats report
typewriterctl --json status        # Machine-readable JSON output
typewriterctl stats [--reset]      # Print or reset memory-only session keystroke/WPM statistics
typewriterctl pause | resume | toggle
typewriterctl volume 80            # Master volume 0..100
typewriterctl pack holy-panda      # Switch built-in or custom pack
typewriterctl packs                # List all available built-in and custom packs
typewriterctl set low_cut_enabled on
typewriterctl set pitch_semitones -1.5
typewriterctl set tone_tilt 0.35
typewriterctl set favorite_packs buckling,eg-oreo,topre-pbt
typewriterctl set media_boost_enabled on
typewriterctl set media_boost_db 12
typewriterctl set remember_device_profiles on
typewriterctl set toggle_hotkey ctrl+opt+cmd+k
typewriterctl set next_pack_hotkey ctrl+opt+cmd+p
typewriterctl set show_session_stats on
typewriterctl set mute_on_builtin_speaker on
typewriterctl set mute_on_mic_active on
typewriterctl set room_resonance 0.20
typewriterctl set app_rule us.zoom.xos=mute
typewriterctl import-pack ~/Downloads/mechvibes-pack --name my-nk-cream
typewriterctl reload               # Reload config.json and active sound pack
typewriterctl test preview         # Trigger 6-keystroke typing rhythm preview
typewriterctl test [category]      # Trigger synthetic keystroke (normal, space, return, bell, ...)
typewriterctl shutdown             # Cleanly terminate running daemon
```

### Daemon Flags (`typewriterd`)

```bash
typewriterd --check-permissions    # Print CGEventTap / IOHIDManager / SecureInput state and exit
typewriterd --self-test-audio      # Play audible stereo chime test via DefaultOutput AU and exit
typewriterd --debug-events         # Print category/action/source/pan events (no characters) in foreground
typewriterd --foreground           # Keep logs attached to terminal
typewriterd --config <path>        # Custom config JSON path
typewriterd --socket <path>        # Custom UNIX IPC socket path
typewriterd --no-input             # Disable hardware input listeners (synthetic/IPC testing)
typewriterd --no-menubar           # Disable macOS NSStatusItem icon
```

## 4. Building from Source & `launchd` Installation

Requires CMake 3.25+, Ninja, Xcode Command Line Tools (`clang++` with C++20/Objective-C++), and macOS 13.0+.

```bash
cmake --preset macos-release
cmake --build --preset macos-release
ctest --preset macos-debug --output-on-failure
```

Available CMake presets in [`CMakePresets.json`](../CMakePresets.json): `macos-debug`, `macos-asan`, `macos-release`, `macos-universal`.

### Persistent User Agent Script (`launchd`)

To build, sign, install into `~/Applications/TypewriterDaemon.app`, symlink `~/.local/bin/typewriterctl`, install the Model M pack, and load a `LaunchAgent`:

```bash
./scripts/install-agent.sh
```

To unload the `LaunchAgent` and remove user-installed binaries cleanly (preserving `~/.config/typewriterd/`):

```bash
./scripts/uninstall-agent.sh
```

### Persistent Local Code Signing & Release Packaging

Signing with a stable Keychain code-signing certificate prevents macOS Input Monitoring TCC prompts from invalidating across rebuilds. Generate and trust a local `"TypewriterDaemon Local"` certificate in one command:

```bash
./scripts/setup-local-signing.sh
./scripts/install-agent.sh
```

For universal release packaging with an explicit signing identity:

```bash
SIGN_IDENTITY="Your Signing Cert" ./scripts/package-release.sh --arch universal
```

Optional packaging flags in [`scripts/package-release.sh`](../scripts/package-release.sh):
- `--arch universal|arm64` (default: `universal`)
- `--dsp-only` (builds pure-MIT packages without downloading GPL-2.0 WAV samples)
- `--output <dir>` (default: `dist`)
- `INSTALLER_SIGN_IDENTITY` and `NOTARY_PROFILE` environment variables for signed `.pkg` and `notarytool` stapling

## 5. Building & Installing on Windows 10/11 (x64)

Requires Visual Studio 2022 (MSVC C++20 + Windows 10/11 SDK) and CMake 3.25+.

```powershell
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

Available Windows presets in [`CMakePresets.json`](../CMakePresets.json): `windows-debug`, `windows-release`, `windows-asan`.

### Per-User Installation & Packaging Scripts

```powershell
# Build from source, install to %LOCALAPPDATA%\Programs\TypewriterDaemon, add PATH, and enable Launch at Login
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\install-agent.ps1

# Uninstall binaries and autostart entry (preserves %APPDATA%\typewriterd)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\uninstall-agent.ps1

# Create distributable Windows Setup EXE, portable ZIP, WinGet manifest, and checksums
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\package-windows.ps1
```

### Windows Configuration Paths & Diagnostics

- **Config file**: `%APPDATA%\typewriterd\config.json`
- **Custom sound packs**: `%APPDATA%\typewriterd\packs\<pack>\pack.json`
- **IPC endpoint**: Per-user owner-only Named Pipe derived from `%LOCALAPPDATA%\typewriterd\run\control.sock`
- **Default Toggle Mute hotkey**: `Ctrl+Alt+Shift+M` (avoids Windows 11 reserved `Ctrl+Alt+Win` Microsoft 365 shortcuts)

```powershell
typewriterd.exe --check-permissions
typewriterd.exe --self-test-audio
typewriterctl.exe status
```

> **Windows UIPI Note**: Standard-privilege processes cannot receive `RawInput` while an elevated (Administrator) window is focused. `typewriterd` automatically detects this and displays `Paused (Elevated App / UIPI)` until focus returns to standard windows.
