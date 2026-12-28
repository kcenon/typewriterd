# Installation & Usage Guide

`typewriterd` ships for **macOS 13.0+ (Universal `arm64` + `x86_64`)** (`TypewriterDaemon.app` + `typewriterctl`) and **Windows 10/11 (`x64`)** (`typewriterd.exe` + `typewriterctl.exe`).

![Cross-Platform Quick Setup Flow](images/setup-flow.svg)

## 1. Install from Prebuilt Releases or Package Managers

Prebuilt packages on the [GitHub Releases](https://github.com/kcenon/typewriterd/releases) page bundle the recorded IBM Model M WAV sound pack (`buckling`), all **15 zero-dependency MIT built-in DSP synthesizers**, and native binaries.

### 1.1 Release Assets (`v0.5.0`)

| Artifact | Platform | Contents | Notes |
| --- | --- | --- | --- |
| `TypewriterDaemon-0.5.0-macos-universal.dmg` | macOS | `TypewriterDaemon.app` + `/Applications` drag link | Recommended for macOS GUI installation |
| `TypewriterDaemon-0.5.0-macos-universal.pkg` | macOS | `TypewriterDaemon.app` + `/usr/local/bin/typewriterctl` symlink | Automated install via `Installer.app` or `installer` CLI |
| `TypewriterDaemon-0.5.0-macos-universal.zip` | macOS | Portable `TypewriterDaemon.app` archive | Suitable for scripted deployment |
| `TypewriterDaemon-0.5.0-windows-x64-setup.exe` | Windows | Per-user installer (`--silent` / `--uninstall` supported) | Installs to `%LOCALAPPDATA%\Programs\TypewriterDaemon`, Start Menu, User `PATH`, Launch at Login, and Installed Apps (`uninstall.exe`) |
| `TypewriterDaemon-0.5.0-windows-x64.zip` | Windows | Portable `typewriterd.exe`, `typewriterctl.exe`, and bundled `buckling` pack | Extract anywhere and run with zero registry changes |
| `kcenon.TypewriterDaemon.yaml` | Windows | WinGet singleton manifest | Matches `TypewriterDaemon-0.5.0-windows-x64-setup.exe` SHA-256 |
| `SHA256SUMS.txt` | All | Checksums for macOS and Windows release assets | Verify with `shasum -a 256 -c` (macOS) or `Get-FileHash` (Windows) |

### 1.2 Installing on macOS

Install via the public Homebrew Tap (or locally from [`packaging/homebrew/typewriterdaemon.rb`](../packaging/homebrew/typewriterdaemon.rb)):

```bash
brew install --cask kcenon/tap/typewriterdaemon
```

Or install manually from the `.dmg` / `.pkg` release assets and verify checksums:

```bash
shasum -a 256 -c SHA256SUMS.txt --ignore-missing
```

#### Quarantine Note for Unsigned Open-Source macOS Builds

Standard GitHub release builds are ad-hoc signed without paid Apple Developer ID notarization. If macOS displays a Gatekeeper prompt on first open, clear the quarantine attribute after copying `TypewriterDaemon.app` into `/Applications`:

```bash
xattr -dr com.apple.quarantine /Applications/TypewriterDaemon.app
```

### 1.3 Installing on Windows 10/11 (`x64`)

No Administrator privileges and no OS privacy toggles are required to install or run `typewriterd` on Windows.

#### Option A: Setup Installer (`setup.exe`, Recommended)

Download `TypewriterDaemon-0.5.0-windows-x64-setup.exe` from [GitHub Releases](https://github.com/kcenon/typewriterd/releases) (or use the locally packaged artifact under `dist/`) and verify integrity if desired:

```powershell
Get-FileHash .\TypewriterDaemon-0.5.0-windows-x64-setup.exe -Algorithm SHA256
```

Run interactively (double-click) or unattended from PowerShell:

```powershell
# Interactive GUI wizard
.\TypewriterDaemon-0.5.0-windows-x64-setup.exe

# Silent per-user install (no prompts)
.\TypewriterDaemon-0.5.0-windows-x64-setup.exe --silent
```

What the installer configures (all per-user under `HKCU` and `%LOCALAPPDATA%`):
- Extracts `typewriterd.exe`, `typewriterctl.exe`, `uninstall.exe`, `LICENSE`, `README.md`, and bundled `packs\buckling\` into `%LOCALAPPDATA%\Programs\TypewriterDaemon` (verifying embedded payload SHA-256 via Windows CNG `BCrypt`).
- Creates Start Menu shortcuts (`TypewriterDaemon` and `Uninstall TypewriterDaemon`).
- Appends `%LOCALAPPDATA%\Programs\TypewriterDaemon` to your User `PATH` so `typewriterctl` works from any new terminal.
- Registers `TypewriterDaemon` under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (Launch at Login) and Windows **Settings > Apps > Installed apps** (`HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\TypewriterDaemon`).
- Launches `typewriterd.exe` immediately in the Windows system tray.

Supported installer CLI switches:

| Switch | Alias | Effect |
| --- | --- | --- |
| `--silent` | `/S`, `/s`, `/quiet` | Run without GUI prompts |
| `--install-dir <path>` | - | Override destination directory (default `%LOCALAPPDATA%\Programs\TypewriterDaemon`) |
| `--no-autostart` | - | Do not add `HKCU\...\Run` Launch at Login entry |
| `--no-launch` | - | Do not start `typewriterd.exe` after installation |
| `--no-path` | - | Do not modify User `PATH` |
| `--no-shortcuts` | - | Do not create Start Menu shortcuts |
| `--no-registry` | - | Do not write Add/Remove Programs uninstall registration |
| `--uninstall` | `/uninstall` | Stop running daemon and remove installation cleanly (preserves `%APPDATA%\typewriterd`) |

> **Windows SmartScreen Note**: Unsigned open-source `.exe` releases may trigger a Microsoft Defender SmartScreen prompt on first launch. Verify the SHA-256 hash against `SHA256SUMS.txt`, then click **More info -> Run anyway**.

#### Option B: Windows Package Manager (`winget`)

Windows 10/11 includes `winget` natively. The repository provides a validated singleton manifest at [`packaging/winget/kcenon.TypewriterDaemon.yaml`](../packaging/winget/kcenon.TypewriterDaemon.yaml) (also attached to each GitHub Release):

```powershell
# Public WinGet catalog install (once the release manifest is submitted and merged into microsoft/winget-pkgs)
winget install kcenon.TypewriterDaemon

# Direct install from a local/release manifest (requires a published GitHub Release asset URL)
winget settings --enable LocalManifestFiles
winget install --manifest .\packaging\winget\kcenon.TypewriterDaemon.yaml

# Validate the manifest locally
winget validate --manifest .\packaging\winget\kcenon.TypewriterDaemon.yaml
```

To uninstall after a Setup EXE or WinGet installation, use **Settings > Apps > Installed apps**, run `%LOCALAPPDATA%\Programs\TypewriterDaemon\uninstall.exe`, or run `winget uninstall kcenon.TypewriterDaemon`. User configuration and custom packs in `%APPDATA%\typewriterd` are preserved.

#### Option C: Portable Archive (`.zip`)

Extract `TypewriterDaemon-0.5.0-windows-x64.zip` to any folder and launch `typewriterd.exe`. No registry entries, Start Menu shortcuts, or `PATH` changes are made.

#### Option D: Source Build & Per-User Agent Script (`install-agent.ps1`)

See [Section 5](#5-building--installing-on-windows-1011-x64) for building from source and installing via `scripts/install-agent.ps1`.

## 2. Permissions & Platform Security Boundaries

### macOS: Input Monitoring TCC & Secure Event Input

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

When macOS **Secure Event Input** (`EnableSecureEventInput`) is active (password fields, Touch ID, `sudo` prompts, or Terminal's *Secure Keyboard Entry*), macOS suspends third-party callbacks automatically; `typewriterd` resets modifier state and resumes immediately when normal focus returns.

### Windows: RawInput, Secure Desktop & UIPI

On Windows, passive `RawInput` (`RIDEV_INPUTSINK`) requires **no administrator rights and no privacy settings toggles**. Keystroke sound works immediately upon launching `typewriterd.exe`:

```powershell
typewriterd.exe --check-permissions
# Expected:
# input_monitoring_raw_input=granted
# secure_event_input=inactive
```

Two built-in Windows security boundaries apply by design:
- **Secure Desktop**: UAC elevation prompts and the Windows Lock Screen run on an isolated desktop (`secure_event_input=active`). `typewriterd` clears held-key state and resumes automatically when the standard desktop returns.
- **UIPI (Elevated Windows)**: Windows User Interface Privilege Isolation prevents standard-privilege processes from receiving `RawInput` while an elevated (Run as Administrator) window has focus. `typewriterd` detects this automatically, displays `Paused (Elevated App / UIPI)` in the tray menu (`auto_mute_reason: "elevated_window"` in `typewriterctl status`), and resumes immediately when returning to non-elevated applications.
- **Password Managers**: Because Windows does not expose a global OS flag for regular in-app password inputs, add password managers (e.g., `1Password.exe`, `Bitwarden.exe`, `KeePass.exe`) to `app_rules` as `"mute"` if desired.

## 3. Menu Bar / System Tray Controls, Preferences UI & `typewriterctl`

![macOS Menu Bar, Windows System Tray, and CLI Control Guide](images/menubar-guide.svg)

All menu bar, system tray, and Preferences UI strings localize automatically into **English** or **Korean** according to the OS display language.

- **macOS**: Click the keycap icon in the menu bar to open the dropdown menu (with inline volume slider).
- **Windows**: **Left-click** the keycap icon in the system tray to open the floating **Volume Slider Flyout**; **right-click** to open the full context menu.

### Menu & Preferences Actions

| Menu Item | Action |
| --- | --- |
| Status Header | Displays version (`0.5.0`) and live state (`Active`, `Paused`, `Paused (Secure Input)`, `Paused (Elevated App / UIPI)` on Windows, `Muted (Built-in Speaker)`, `Muted (Mic Active)`, `Muted (App Rule)`, `Input Monitoring Required` on macOS, or `Disabled`) |
| Session Stats Row | Optional 1-line summary (`Session: N keys \| W WPM (peak P)`) tracked strictly in memory when `show_session_stats` is enabled |
| **Pause Sound** / **Resume Sound** | Manually toggles playback and flushes active voices without overwriting automatic Smart Auto-Mute state; displays your configured `toggle_hotkey` |
| **Volume** Slider | Smoothly adjusts master volume (`0%..100%`) inline inside the macOS menu or via the Windows left-click tray flyout |
| **Sound Pack >** | Groups all 16 out-of-the-box packs (`buckling` + 15 MIT DSP presets) and custom packs by category (`Favorites`, `Buckling & Clicky`, `Typewriter`, `Tactile`, `Linear`, `Topre`, `Custom Packs`), with 1-click favorite pinning |
| **Smart Auto-Mute >** | Toggles **Mute on Built-in Speaker**, **Mute When Mic Active**, **Global Mute Hotkey**, **Low-Cut (~140 Hz)**, **Auto-Boost During Music**, and 1-click **Mute Active App** / **Use Current Pack for Active App** rules (external keyboards are never auto-muted) |
| **Test Sound >** | Triggers synthetic **Typing Rhythm Preview** (6-stroke cadence), **Normal Key**, **Spacebar**, or **Return** sounds |
| **Preferences...** (`Cmd+,` on macOS) | Opens the native 3-tab Preferences window (AppKit on macOS; DPI-aware Common Controls v6 on Windows): **Audio & Device** (Pack + Preview, Volume, Pitch Shift, Tone Balance, Low-Cut, Media Boost, Margin Bell, Auto-Idle, Pack Normalization, Per-Device Profiles), **Smart Rules & Hotkeys** (Smart Auto-Mute, GUI App Rules with Running Apps picker, interactive Hotkey Recorders), and **Session & Updates** (live Stats, Reset, Update Check), plus **Open Packs Folder** & **Import Pack...** |
| **Launch at Login** | Toggles user login auto-start using `SMAppService` (macOS 13+) or `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (Windows) |
| **Input Monitoring Settings...** | macOS only: opens Privacy & Security Input Monitoring settings |
| **Reload Configuration** | Re-reads `config.json` and reloads the active sound pack (manual file edits also hot-reload automatically within ~250 ms) |
| **Check for Updates...** | Explicitly queries the latest release tag on GitHub on user click only (zero background polling) |
| **Quit TypewriterDaemon** (`Cmd+Q` on macOS) | Stops the background daemon cleanly |

Pass `--no-menubar` on either macOS or Windows to launch `typewriterd` headlessly without a menu bar or tray icon.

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
typewriterctl set toggle_hotkey ctrl+opt+cmd+k      # Windows example: ctrl+alt+shift+m (win/alt aliases supported)
typewriterctl set next_pack_hotkey ctrl+opt+cmd+p
typewriterctl set show_session_stats on
typewriterctl set mute_on_builtin_speaker on
typewriterctl set mute_on_mic_active on
typewriterctl set room_resonance 0.20
typewriterctl set app_rule us.zoom.xos=mute         # Windows example: Zoom.exe=mute
typewriterctl import-pack ~/Downloads/mechvibes-pack --name my-nk-cream
typewriterctl reload               # Reload config.json and active sound pack
typewriterctl test preview         # Trigger 6-keystroke typing rhythm preview
typewriterctl test [category]      # Trigger synthetic keystroke (normal, space, return, bell, ...)
typewriterctl shutdown             # Cleanly terminate running daemon
```

### Daemon Flags (`typewriterd` / `typewriterd.exe`)

```bash
typewriterd --check-permissions    # Print input backend and Secure Input/Desktop state and exit
typewriterd --self-test-audio      # Play audible stereo burst test via CoreAudio/WASAPI and exit
typewriterd --debug-events         # Print category/action/source/pan events (no characters) in foreground
typewriterd --foreground           # Attach console/terminal logging
typewriterd --config <path>        # Custom config.json path
typewriterd --socket <path>        # Custom IPC endpoint (AF_UNIX path on macOS; Named Pipe seed on Windows)
typewriterd --no-input             # Disable hardware input listeners (synthetic/IPC testing)
typewriterd --no-menubar           # Disable macOS NSStatusItem or Windows system tray icon
typewriterd --version              # Print version and exit
```

## 4. Building from Source & `launchd` Installation (macOS)

Requires CMake 3.25+, Ninja, Xcode Command Line Tools (`clang++` with C++20/Objective-C++), and macOS 13.0+.

```bash
cmake --preset macos-release
cmake --build --preset macos-release
ctest --preset macos-debug --output-on-failure
```

Available macOS CMake presets in [`CMakePresets.json`](../CMakePresets.json): `macos-debug`, `macos-asan`, `macos-release`, `macos-universal`.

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

## 5. Building & Installing on Windows 10/11 (`x64`)

Requires Visual Studio 2022 or newer (MSVC C++20 + Windows 10/11 SDK) and CMake 3.25+. `CMakePresets.json` auto-detects the installed Visual Studio version.

```powershell
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

Available Windows presets in [`CMakePresets.json`](../CMakePresets.json): `windows-debug`, `windows-release`, `windows-asan`.

> **ASan Runtime Note**: When running `ctest --preset windows-asan` outside a Visual Studio Developer PowerShell, ensure the MSVC host runtime directory containing `clang_rt.asan_dynamic-x86_64.dll` is on `$env:PATH`.

### Per-User Agent & Packaging Scripts

```powershell
# Build from source, install to %LOCALAPPDATA%\Programs\TypewriterDaemon, add User PATH, and enable Launch at Login
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\install-agent.ps1

# Optional flags: -InstallDir <path>, -DspOnly, -NoStart, -NoAutoStart

# Uninstall binaries and autostart entry (preserves %APPDATA%\typewriterd)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\uninstall-agent.ps1

# Create distributable Windows Setup EXE, portable ZIP, WinGet manifest, and checksums in dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\package-windows.ps1
```

Optional packaging flags in [`scripts/package-windows.ps1`](../scripts/package-windows.ps1):
- `-DspOnly`: builds pure-MIT packages without bundling GPL-2.0 WAV samples.
- `-Output <dir>`: destination folder (default `dist`).
- `-SkipBuild` / `-SkipTests`: reuse existing Release build outputs.
- `SIGN_PFX`, `SIGN_PFX_PASSWORD`, `SIGN_TIMESTAMP_URL` environment variables for Authenticode signing via `signtool.exe`.

### Windows Configuration Paths & Diagnostics

- **Config file**: `%APPDATA%\typewriterd\config.json`
- **Custom sound packs**: `%APPDATA%\typewriterd\packs\<pack>\pack.json`
- **Bundled release packs**: `%LOCALAPPDATA%\Programs\TypewriterDaemon\packs\<pack>\pack.json`
- **IPC endpoint**: Per-user owner-DACL Named Pipe (`PIPE_REJECT_REMOTE_CLIENTS`) derived from `%LOCALAPPDATA%\typewriterd\run\control.sock`
- **Default Toggle Mute hotkey**: `Ctrl+Alt+Shift+M` (`"ctrl+opt+shift+m"`, avoiding the Windows 11 reserved `Ctrl+Alt+Win` Microsoft 365 shortcut)

```powershell
typewriterd.exe --check-permissions
typewriterd.exe --self-test-audio
typewriterctl.exe status
```
