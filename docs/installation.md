# Installation & Usage Guide

`typewriterd` ships as a Universal (`arm64` + `x86_64`) macOS application bundle (`TypewriterDaemon.app`) and matching CLI utility (`typewriterctl`) for macOS 13.0 (Ventura) or newer.

![Quick Setup Flow](images/setup-flow.png)

## 1. Install from Prebuilt Releases or Homebrew Cask

Prebuilt packages on the [GitHub Releases](https://github.com/kcenon/typewriterd/releases) page include the IBM Model M recorded WAV sound pack (`buckling`), built-in DSP synthesizers (`buckling-dsp`, `typewriter`, `topre`, `linear`, `mx-blue`), and universal binaries.

| Artifact | Contents | Notes |
| --- | --- | --- |
| `TypewriterDaemon-0.2.0-macos-universal.dmg` | `TypewriterDaemon.app` + `/Applications` drag link | Recommended for GUI installation |
| `TypewriterDaemon-0.2.0-macos-universal.pkg` | `TypewriterDaemon.app` + `/usr/local/bin/typewriterctl` symlink | Automated system install via `Installer.app` or `installer` CLI |
| `TypewriterDaemon-0.2.0-macos-universal.zip` | Portable `TypewriterDaemon.app` archive | Suitable for scripted deployment |
| `SHA256SUMS.txt` | Checksums for `.dmg`, `.pkg`, and `.zip` | Verify with `shasum -a 256 -c SHA256SUMS.txt` |

A Homebrew Cask manifest template is also provided at [`packaging/homebrew/typewriterdaemon.rb`](../packaging/homebrew/typewriterdaemon.rb) (updated from release checksums via `./scripts/generate-homebrew-cask.sh`):

```bash
brew install --cask ./packaging/homebrew/typewriterdaemon.rb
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
3. Enable the toggle for **TypewriterDaemon**.
4. Confirm both listeners report `granted`:

```bash
/Applications/TypewriterDaemon.app/Contents/MacOS/typewriterd --check-permissions
# Expected: CG=granted HID=granted
```

> **Tip**: If you upgrade from a local source build to a release package with a different code signature and macOS keeps prompting or shows `not_granted`, toggle **TypewriterDaemon** off/on in Input Monitoring or reset TCC once with `tccutil reset ListenEvent com.kcenon.typewriterd`.

## 3. Menu Bar Controls, Preferences UI & `typewriterctl`

![macOS Menu Bar and CLI Control Guide](images/menubar-guide.png)

Menu bar and Preferences UI strings localize automatically into **English** or **Korean** according to macOS system language settings.

### Menu Bar & Preferences Actions

| Menu Item | Action |
| --- | --- |
| Status Header | Displays version (`0.2.0`) and current state (`Active`, `Paused`, `Paused (Secure Input)`, `Muted (Built-in Speaker)`, `Muted (Mic Active)`, `Muted (App Rule)`, `Input Monitoring Required`, or `Disabled`) |
| **Pause Sound** / **Resume Sound** (`Ctrl+Opt+Cmd+M`) | Manually toggles playback and flushes active voices without overwriting automatic Smart Auto-Mute state |
| Inline **Volume** Slider | Smoothly adjusts master volume (`0%..100%`) directly inside the open menu without closing it |
| **Sound Pack >** | Hot-swaps between `buckling`, `buckling-dsp`, `typewriter`, `topre`, `linear`, `mx-blue`, and custom packs in `~/.config/typewriterd/packs/` |
| **Smart Auto-Mute >** | Toggles **Mute on Built-in Speaker**, **Mute When Mic Active**, **Global Mute Hotkey (`Ctrl+Opt+Cmd+M`)**, and displays the frontmost bundle ID |
| **Test Sound >** | Triggers synthetic **Normal Key**, **Spacebar**, or **Return** sounds for device verification |
| **Preferences...** (`Cmd+,`) | Opens the native AppKit Preferences window for sliders (Volume, Key-Up Gain, Auto-Repeat Hz, Stereo Pan, Velocity Dynamics, Room Resonance), Margin Bell, Auto-Idle, Pack Normalization, Smart Auto-Mute toggles, Packs Folder shortcut, and Update Check |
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
typewriterctl pause | resume | toggle
typewriterctl volume 80            # Master volume 0..100
typewriterctl pack topre           # Switch pack: buckling, buckling-dsp, typewriter, topre, linear, mx-blue, or custom name
typewriterctl packs                # List all available built-in and custom packs
typewriterctl set mute_on_builtin_speaker on
typewriterctl set mute_on_mic_active on
typewriterctl set room_resonance 0.20
typewriterctl set app_rule us.zoom.xos=mute
typewriterctl import-pack ~/Downloads/mechvibes-pack --name my-nk-cream
typewriterctl reload               # Reload config.json and active sound pack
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

Signing with a stable Keychain code-signing certificate prevents macOS Input Monitoring TCC prompts from invalidating across rebuilds:

```bash
SIGN_IDENTITY="Your Signing Cert" ./scripts/package-release.sh --arch universal
```

Optional packaging flags in [`scripts/package-release.sh`](../scripts/package-release.sh):
- `--arch universal|arm64` (default: `universal`)
- `--dsp-only` (builds pure-MIT packages without downloading GPL-2.0 WAV samples)
- `--output <dir>` (default: `dist`)
- `INSTALLER_SIGN_IDENTITY` and `NOTARY_PROFILE` environment variables for signed `.pkg` and `notarytool` stapling
