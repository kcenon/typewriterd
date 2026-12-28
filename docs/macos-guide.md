# macOS 13+ Installation & Usage Guide

Dedicated installation, permissions, AppKit Menu Bar, Preferences UI, `launchd` setup, code signing, and packaging guide for **macOS 13.0+ (Universal `arm64` + `x86_64`)**.

Looking for Windows? See the [Windows 10/11 Guide](windows-guide.md). For shared CLI flags and cross-platform comparison, see the [Installation Hub & CLI Reference](installation.md).

![macOS 13+ Universal 3-Step Onboarding Flow](images/setup-flow-macos.svg)

## 1. Install on macOS

### Option A: Homebrew Cask (Recommended)

Install via the public Homebrew Tap (or inspect [`packaging/homebrew/typewriterdaemon.rb`](../packaging/homebrew/typewriterdaemon.rb)):

```bash
brew install --cask kcenon/tap/typewriterdaemon
```

### Option B: Prebuilt `.dmg`, `.pkg`, or `.zip` from GitHub Releases

Download from [GitHub Releases](https://github.com/kcenon/typewriterd/releases). Standard releases bundle the 64 recorded IBM Model M WAV samples (`buckling`), all **15 zero-dependency MIT built-in DSP synthesizers**, and Universal (`arm64` + `x86_64`) binaries.

| Artifact | Contents | Best For |
| --- | --- | --- |
| `TypewriterDaemon-0.5.0-macos-universal.dmg` | `TypewriterDaemon.app` + `/Applications` drag link | GUI installation |
| `TypewriterDaemon-0.5.0-macos-universal.pkg` | `TypewriterDaemon.app` + `/usr/local/bin/typewriterctl` symlink | Automated install via `Installer.app` or `installer` CLI |
| `TypewriterDaemon-0.5.0-macos-universal.zip` | Portable `TypewriterDaemon.app` archive | Scripted deployment |

Verify checksums against `SHA256SUMS.txt` if desired:

```bash
shasum -a 256 -c SHA256SUMS.txt --ignore-missing
```

#### Quarantine Note for Unsigned Open-Source Builds

Standard GitHub release builds are ad-hoc signed without paid Apple Developer ID notarization. If macOS displays a Gatekeeper prompt on first open, clear the quarantine attribute after copying `TypewriterDaemon.app` into `/Applications`:

```bash
xattr -dr com.apple.quarantine /Applications/TypewriterDaemon.app
```

## 2. Grant Input Monitoring Permission (TCC)

`typewriterd` observes global key events strictly passively (`CGEventTap` `.listenOnly` + `IOHIDManager` `kIOHIDOptionsTypeNone`) and requires macOS **Input Monitoring** consent:

1. Launch `/Applications/TypewriterDaemon.app`.
2. Click the keycap icon in the top macOS menu bar and choose **Grant Input Monitoring Permission...** (or open **System Settings > Privacy & Security > Input Monitoring**).
3. Enable the toggle for **TypewriterDaemon**. No restart is required: the daemon polls every 2 seconds and attaches listeners automatically once access is granted.
4. Confirm both listeners report `granted`:

```bash
/Applications/TypewriterDaemon.app/Contents/MacOS/typewriterd --check-permissions
# Expected: CG=granted HID=granted
```

> **Tip**: If you switch from a local ad-hoc source build to a release package (changing the binary CDHash) and macOS shows `CG=missing`, remove (`-`) **TypewriterDaemon.app** and re-add (`+`) it under Input Monitoring, or reset TCC once with `tccutil reset ListenEvent com.kcenon.typewriterd`. To preserve TCC approval across local rebuilds, run `./scripts/setup-local-signing.sh`.

### Secure Event Input

When macOS **Secure Event Input** (`EnableSecureEventInput`) is active (password fields, Touch ID prompts, `sudo`, or Terminal's *Secure Keyboard Entry*), macOS blocks third-party input callbacks by design. `typewriterd` clears modifier state, reports `secure_input: true`, and resumes automatically when normal focus returns.

## 3. macOS Menu Bar & 3-Tab AppKit Preferences

![macOS 13+ Menu Bar and CLI Control Guide](images/menubar-macos.svg)

Menu bar and Preferences strings localize automatically into **English** or **Korean** according to macOS system language settings.

| Menu Item | Action |
| --- | --- |
| Status Header | Displays version (`0.5.0`) and live state (`Active`, `Paused`, `Paused (Secure Input)`, `Muted (Built-in Speaker)`, `Muted (Mic Active)`, `Muted (App Rule)`, `Input Monitoring Required`, or `Disabled`) |
| Session Stats Row | Optional 1-line memory-only summary (`Session: N keys \| W WPM (peak P)`) when `show_session_stats` is enabled |
| **Pause Sound** / **Resume Sound** | Manual toggle with default shortcut `Ctrl+Opt+Cmd+M` (`toggle_hotkey`) |
| Inline **Volume** Slider | Adjusts master volume (`0%..100%`) directly inside the open dropdown without closing it |
| **Sound Pack >** | Categorized menu (`Favorites`, `Buckling & Clicky`, `Typewriter`, `Tactile`, `Linear`, `Topre`, `Custom Packs`) covering `buckling` + 15 MIT DSP synths |
| **Smart Auto-Mute >** | Toggles **Mute on Built-in Speaker** (`ispk`/`hdpn` HAL data source), **Mute When Mic Active**, **Global Mute Hotkey**, **Low-Cut (~140 Hz)**, **Auto-Boost During Music** (CoreAudio Process Objects), and 1-click **Mute Active App** / **Use Current Pack for Active App** rules (external keyboards are never auto-muted) |
| **Test Sound >** | Triggers synthetic **Typing Rhythm Preview** (6-stroke cadence), **Normal Key**, **Spacebar**, or **Return** |
| **Preferences...** (`Cmd+,`) | Opens the 3-tab AppKit Preferences window (**Audio & Device**, **Smart Rules & Hotkeys** with GUI bundle-ID rules & `NSEvent` Hotkey Recorder, **Session & Updates**) plus **Open Packs Folder** & **Import Pack...** |
| **Launch at Login** | Toggles user login auto-start via `SMAppService` (macOS 13+) |
| **Input Monitoring Settings...** | Opens System Settings > Privacy & Security > Input Monitoring |
| **Reload Configuration** | Re-reads `~/.config/typewriterd/config.json` (manual edits also hot-reload in ~250 ms via `DISPATCH_SOURCE_TYPE_VNODE`) |
| **Check for Updates...** | Explicitly queries the latest GitHub Release tag on click only |
| **Quit TypewriterDaemon** (`Cmd+Q`) | Stops the background daemon cleanly |

## 4. macOS Paths & Diagnostics

- **Config file**: `~/.config/typewriterd/config.json` (default `toggle_hotkey`: `"ctrl+opt+cmd+m"`)
- **Custom sound packs**: `~/.config/typewriterd/packs/<pack>/pack.json`
- **Bundled release packs**: `TypewriterDaemon.app/Contents/Resources/packs/<pack>/pack.json`
- **Control IPC socket & lock**: `~/Library/Application Support/typewriterd/run/control.sock` (`AF_UNIX` + `flock`)

```bash
# Check TCC Input Monitoring and Secure Event Input status
/Applications/TypewriterDaemon.app/Contents/MacOS/typewriterd --check-permissions

# Test CoreAudio DefaultOutput burst playback and auto-idle suspend
/Applications/TypewriterDaemon.app/Contents/MacOS/typewriterd --self-test-audio

# Run in foreground with category/action trace (never logs characters)
/Applications/TypewriterDaemon.app/Contents/MacOS/typewriterd --foreground --debug-events

# Example macOS per-app rule and pack download
typewriterctl set app_rule us.zoom.xos=mute
./scripts/install-buckling-pack.sh
```

See [installation.md](installation.md#2-typewriterctl-cli--daemon-flags-reference) for the full `typewriterctl` command reference and [sound-packs.md](sound-packs.md) for all `config.json` options.

## 5. Building from Source, `launchd` Agent & Packaging

Requires macOS 13.0+, Xcode Command Line Tools (`clang++` with C++20/Objective-C++), CMake 3.25+, and Ninja.

```bash
# Debug build and unit tests
cmake --preset macos-debug
cmake --build --preset macos-debug
ctest --preset macos-debug --output-on-failure

# AddressSanitizer + UndefinedBehaviorSanitizer build and tests
cmake --preset macos-asan
cmake --build --preset macos-asan
ctest --preset macos-asan --output-on-failure

# Release build + signing
cmake --preset macos-release
cmake --build --preset macos-release
./scripts/sign-bundle.sh build/macos-release/TypewriterDaemon.app
```

Available macOS presets in [`CMakePresets.json`](../CMakePresets.json): `macos-debug`, `macos-asan`, `macos-release`, `macos-universal`.

### Persistent Local Code Signing & `launchd` User Agent

Generating a 10-year local Keychain certificate (`"TypewriterDaemon Local"`) prevents TCC Input Monitoring grants from resetting across local rebuilds:

```bash
./scripts/setup-local-signing.sh
./scripts/install-agent.sh
```

`install-agent.sh` builds `TypewriterDaemon.app`, installs it into `~/Applications/TypewriterDaemon.app`, symlinks `~/.local/bin/typewriterctl`, installs the Model M `buckling` pack if absent, and loads the `LaunchAgent`. Restart or uninstall cleanly (preserving `~/.config/typewriterd/`) with:

```bash
launchctl kickstart -k "gui/$(id -u)/com.kcenon.typewriterd"
./scripts/uninstall-agent.sh
```

### Universal Packaging & Homebrew Cask Generation

```bash
./scripts/package-release.sh
```

Produces `TypewriterDaemon-<version>-macos-universal.{dmg,pkg,zip}` and `SHA256SUMS.txt` under `dist/`. Regenerate `packaging/homebrew/typewriterdaemon.rb` from `dist/SHA256SUMS.txt` using `./scripts/generate-homebrew-cask.sh`.

Optional flags and signing environment variables in [`scripts/package-release.sh`](../scripts/package-release.sh):
- `--arch universal|arm64` (default: `universal`)
- `--dsp-only` (omit GPL-2.0 Model M WAV samples for a pure-MIT build)
- `--output <dir>` (default: `dist`)
- `SIGN_IDENTITY="Developer ID Application: ..."` / `INSTALLER_SIGN_IDENTITY="Developer ID Installer: ..."` (Hardened Runtime via `packaging/macos/entitlements.plist`)
- `NOTARY_PROFILE="<keychain-profile>"` (submits and staples `.dmg` and `.pkg` via `xcrun notarytool`)
